/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "module_safety.h"

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string_view>
#include <vector>

namespace {

constexpr char kTag[] = "HyperChangerGuiSfAnim";
constexpr char kConfigPath[] = "/data/user/0/com.miui.home/files/hyperchanger-launch-tilt";
constexpr char kStatusPath[] = "/data/user/0/com.miui.home/files/hyperchanger-launch-status";
constexpr float kPi = 3.14159265358979323846f;

using HookFn = int (*)(void *, void *, void **);

using StartSfAnimFn = void *(*)(void *tx, const void *sp_sc, const void *sp_params);
using AdjustSfAnimFn = void *(*)(void *tx, const void *sp_sc, const void *sp_params);
using StopSfAnimFn = void *(*)(void *tx, const void *sp_sc, int anim_id);

using TxCtorFn = void (*)(void *tx);
using TxClearFn = void (*)(void *tx);
using TxSetSurfaceRotationFn = void *(*)(
    void *tx, const void *sp_sc,
    float rot_x, float rot_y, float rot_z,
    float center_off_x, float center_off_y,
    float layer_off_x, float layer_off_y, float layer_off_z,
    float cam_degree, float space_depth);
using TxSetCornerRadiusFn = void *(*)(void *tx, const void *sp_sc, float corner_radius);
using TxApplyFn = int (*)(void *tx, bool synchronous, bool one_way);

using RefIncStrongFn = void (*)(const void *ref, const void *id);
using RefDecStrongFn = void (*)(const void *ref, const void *id);
using OnSfAnimStatusFn = void (*)(void *listener, int status, int anim_id);

struct LaunchCurveConfig {
    bool enabled = false;
    bool icon_no_clip = false;
    bool tilt_enabled = true;
    bool use_system_spring = true; // v0.5.3 patch A: tilt only, keep native spring
    float damping = 0.82f;
    float response_sec = 0.26f;
    float tilt_max_rad = 8.0f * kPi / 180.0f; // v0.5.4 patch E: default 8 deg
    float tilt_power = 0.78f;
    float corner_scale = 1.0f; // v0.5.3 patch A: never scale corners
    float max_duration_sec = 0.46f;
    float velocity_boost = 1.0f; // v0.5.3 patch A: never boost velocity
    float display_w = 0.0f;
    float display_h = 0.0f;
    // v0.6.0 animation style (parameter approximation only; this module has
    // only a Surface tilt layer, no true genie/capsule morphing):
    // 0 Depth tilt, 1 iOS27 soft, 2 HyperOS system spring (subtle tilt),
    // 3 classic genie approx, 4 iOS26 capsule approx.
    int style = 0;
    float style_gain = 1.15f;
    float style_cap_rad = 0.18f;
    float env_rise_lo = 0.08f, env_rise_hi = 0.28f;
    float env_fall_lo = 0.72f, env_fall_hi = 0.96f;
    float size_fade_lo = 0.18f, size_fade_hi = 0.34f;
    float depth_factor = 1.0f;   // <1 stronger perspective, >1 flatter
    float hold_scale = 1.0f;
};

StartSfAnimFn g_orig_start_sf = nullptr;
AdjustSfAnimFn g_orig_adjust_sf = nullptr;
StopSfAnimFn g_orig_stop_sf = nullptr;

TxCtorFn g_tx_ctor = nullptr;
TxClearFn g_tx_clear = nullptr;
TxSetSurfaceRotationFn g_tx_set_surface_rotation = nullptr;
TxSetCornerRadiusFn g_tx_set_corner_radius = nullptr;
TxApplyFn g_tx_apply = nullptr;

RefIncStrongFn g_inc_strong = nullptr;
RefDecStrongFn g_dec_strong = nullptr;
OnSfAnimStatusFn g_orig_on_sf_status = nullptr;

std::mutex g_init_mutex;
std::mutex g_cfg_mutex;
// v0.5.3 patch C: serializes every SurfaceComposerClient::Transaction mutation
// and apply() we perform (worker frame tx, cancel/restore tx, initial reset on
// the caller's tx) so concurrent hook threads and the worker cannot interleave
// rotation writes/applies for the same layer.
// LOCK ORDER (deadlock rule): g_anim_mutex -> g_tx_mutex, never the reverse.
// g_tx_mutex is never held while acquiring g_anim_mutex/g_cfg_mutex/g_init_mutex
// and never held while calling the original start/adjust/stop SFAnimation
// functions (they may synchronously deliver onSFAnimationStatus, which takes
// g_anim_mutex then g_tx_mutex in cancel_active_by_anim_id).
std::mutex g_tx_mutex;
std::atomic<bool> g_started{false};
std::atomic<int64_t> g_last_cfg_check_ms{0};
std::atomic<uint64_t> g_start_calls{0};
std::atomic<uint64_t> g_hw_rewrites{0};
std::atomic<uint64_t> g_tilt_takeovers{0};
std::atomic<uint64_t> g_icon_noclip_rewrites{0};
std::atomic<uint64_t> g_dropped_frames{0}; // v0.5.3 patch B
std::atomic<uint64_t> g_frames_applied{0}; // v0.5.4 patch F diagnostics
std::atomic<uint64_t> g_peak_envelope_x1000{0}; // v0.5.4 patch F diagnostics
// v0.5.5 corner diagnostics: corner/radius springs are parse-only, never rewritten.
std::atomic<uint64_t> g_corner_props_seen{0};
std::atomic<uint64_t> g_corner_rewrites{0}; // invariant: stays 0
std::atomic<uint64_t> g_corner_radius_calls{0}; // invariant: stays 0 (setCornerRadius never called)
std::atomic<int> g_icon_no_clip_runtime{0}; // invariant: 0 at runtime
std::atomic<int> g_icon_no_clip_flag_file{0}; // flag file presence, ignored
std::atomic<int> g_last_corner_start_x100{0};
std::atomic<int> g_last_corner_end_x100{0};
std::atomic<int> g_last_corner_damping_x1000{0};
std::atomic<int> g_last_corner_response_ms{0};
std::atomic<float> g_display_w{0.0f};
std::atomic<float> g_display_h{0.0f};
std::atomic<int> g_style_runtime{0}; // v0.6.0
LaunchCurveConfig g_cfg{};

// --- Direct ELF64 .dynsym resolver via dl_iterate_phdr ---
// Bypasses Android linker namespace restrictions that block dlopen/dlsym on
// private system libraries (/system/lib64/libgui.so, /system/lib64/libutils.so).
struct MappedElfView {
    uintptr_t load_bias = 0;
    const Elf64_Sym *symtab = nullptr;
    const char *strtab = nullptr;
    size_t strsz = 0;
    size_t sym_count = 0;
    bool valid = false;
};

struct PhdrSearch {
    const char *suffix = nullptr;
    MappedElfView result{};
};

uintptr_t resolve_dyn_ptr(uintptr_t load_bias, Elf64_Addr val) {
    if (val == 0) return 0;
    return (val >= load_bias) ? static_cast<uintptr_t>(val) : (load_bias + static_cast<uintptr_t>(val));
}

size_t gnu_hash_sym_count(const uint32_t *gh) {
    if (gh == nullptr) return 0;
    const uint32_t nbuckets = gh[0];
    const uint32_t symoffset = gh[1];
    const uint32_t bloom_size = gh[2];
    if (nbuckets == 0 || nbuckets > 131072 || bloom_size > 131072) return 0;
    const auto *buckets = reinterpret_cast<const uint32_t *>(
        reinterpret_cast<const uint8_t *>(gh + 4) + static_cast<size_t>(bloom_size) * sizeof(uint64_t));
    uint32_t max_sym = 0;
    for (uint32_t i = 0; i < nbuckets; ++i) {
        if (buckets[i] > max_sym) max_sym = buckets[i];
    }
    if (max_sym < symoffset) return symoffset;
    const uint32_t *chains = buckets + nbuckets;
    uint32_t idx = max_sym;
    uint32_t steps = 0;
    while (steps < 65536) {
        const uint32_t entry = chains[idx - symoffset];
        ++idx;
        ++steps;
        if ((entry & 1U) != 0U) break;
    }
    return idx;
}

int find_elf_phdr_cb(struct dl_phdr_info *info, size_t, void *data) {
    auto *search = static_cast<PhdrSearch *>(data);
    if (info == nullptr || info->dlpi_name == nullptr || search->suffix == nullptr) return 0;
    const std::string_view name(info->dlpi_name);
    const std::string_view suffix(search->suffix);
    if (name.size() < suffix.size() || name.substr(name.size() - suffix.size()) != suffix) return 0;

    const uintptr_t load_bias = static_cast<uintptr_t>(info->dlpi_addr);
    const Elf64_Dyn *dyn = nullptr;
    for (Elf64_Half i = 0; i < info->dlpi_phnum; ++i) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf64_Dyn *>(load_bias + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (dyn == nullptr) return 0;

    const Elf64_Sym *symtab = nullptr;
    const char *strtab = nullptr;
    size_t strsz = 0;
    const uint32_t *sysv_hash = nullptr;
    const uint32_t *gnu_hash = nullptr;

    for (size_t i = 0; i < 256 && dyn[i].d_tag != DT_NULL; ++i) {
        switch (dyn[i].d_tag) {
            case DT_SYMTAB:
                symtab = reinterpret_cast<const Elf64_Sym *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_STRTAB:
                strtab = reinterpret_cast<const char *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_STRSZ:
                strsz = static_cast<size_t>(dyn[i].d_un.d_val);
                break;
            case DT_HASH:
                sysv_hash = reinterpret_cast<const uint32_t *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_GNU_HASH:
                gnu_hash = reinterpret_cast<const uint32_t *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            default:
                break;
        }
    }
    if (symtab == nullptr || strtab == nullptr || strsz == 0) return 0;

    size_t count = 0;
    if (sysv_hash != nullptr) {
        count = static_cast<size_t>(sysv_hash[1]);
    } else if (gnu_hash != nullptr) {
        count = gnu_hash_sym_count(gnu_hash);
    }
    if (count == 0 || count > 262144) return 0;

    search->result.load_bias = load_bias;
    search->result.symtab = symtab;
    search->result.strtab = strtab;
    search->result.strsz = strsz;
    search->result.sym_count = count;
    search->result.valid = true;
    return 1;
}

MappedElfView parse_elf_at_base(uintptr_t map_base) {
    MappedElfView view{};
    if (map_base == 0) return view;
    const auto *ehdr = reinterpret_cast<const Elf64_Ehdr *>(map_base);
    if (ehdr->e_ident[EI_MAG0] != ELFMAG0 || ehdr->e_ident[EI_MAG1] != ELFMAG1 ||
        ehdr->e_ident[EI_MAG2] != ELFMAG2 || ehdr->e_ident[EI_MAG3] != ELFMAG3 ||
        ehdr->e_ident[EI_CLASS] != ELFCLASS64 || ehdr->e_machine != EM_AARCH64) {
        return view;
    }
    if (ehdr->e_phentsize != sizeof(Elf64_Phdr) || ehdr->e_phnum == 0 || ehdr->e_phnum > 128) {
        return view;
    }
    const auto *phdrs = reinterpret_cast<const Elf64_Phdr *>(map_base + ehdr->e_phoff);
    uintptr_t min_vaddr = UINTPTR_MAX;
    const Elf64_Phdr *dyn_phdr = nullptr;
    for (Elf64_Half i = 0; i < ehdr->e_phnum; ++i) {
        if (phdrs[i].p_type == PT_LOAD && phdrs[i].p_offset == 0 && phdrs[i].p_vaddr < min_vaddr) {
            min_vaddr = static_cast<uintptr_t>(phdrs[i].p_vaddr);
        } else if (phdrs[i].p_type == PT_DYNAMIC) {
            dyn_phdr = &phdrs[i];
        }
    }
    if (min_vaddr == UINTPTR_MAX || dyn_phdr == nullptr) return view;
    const uintptr_t load_bias = map_base - min_vaddr;
    const auto *dyn = reinterpret_cast<const Elf64_Dyn *>(load_bias + dyn_phdr->p_vaddr);

    const Elf64_Sym *symtab = nullptr;
    const char *strtab = nullptr;
    size_t strsz = 0;
    const uint32_t *sysv_hash = nullptr;
    const uint32_t *gnu_hash = nullptr;

    for (size_t i = 0; i < 256 && dyn[i].d_tag != DT_NULL; ++i) {
        switch (dyn[i].d_tag) {
            case DT_SYMTAB:
                symtab = reinterpret_cast<const Elf64_Sym *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_STRTAB:
                strtab = reinterpret_cast<const char *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_STRSZ:
                strsz = static_cast<size_t>(dyn[i].d_un.d_val);
                break;
            case DT_HASH:
                sysv_hash = reinterpret_cast<const uint32_t *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            case DT_GNU_HASH:
                gnu_hash = reinterpret_cast<const uint32_t *>(resolve_dyn_ptr(load_bias, dyn[i].d_un.d_ptr));
                break;
            default:
                break;
        }
    }
    if (symtab == nullptr || strtab == nullptr || strsz == 0) return view;

    size_t count = 0;
    if (sysv_hash != nullptr) count = static_cast<size_t>(sysv_hash[1]);
    else if (gnu_hash != nullptr) count = gnu_hash_sym_count(gnu_hash);
    if (count == 0 || count > 262144) return view;

    view.load_bias = load_bias;
    view.symtab = symtab;
    view.strtab = strtab;
    view.strsz = strsz;
    view.sym_count = count;
    view.valid = true;
    return view;
}

MappedElfView find_mapped_elf_via_proc_maps(const char *suffix) {
    MappedElfView result{};
    if (suffix == nullptr) return result;
    FILE *fp = std::fopen("/proc/self/maps", "r");
    if (fp == nullptr) return result;
    const std::string_view suffix_sv(suffix);
    char line[512]{};
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        unsigned long long start = 0;
        unsigned long long end = 0;
        unsigned long long offset = 0;
        char perms[8]{};
        int path_pos = 0;
        if (std::sscanf(line, "%llx-%llx %7s %llx %*x:%*x %*u %n",
                        &start, &end, perms, &offset, &path_pos) < 4) {
            continue;
        }
        if (offset != 0 || perms[0] != 'r' || path_pos <= 0) continue;
        std::string_view path(line + path_pos);
        while (!path.empty() && (path.back() == '\n' || path.back() == '\r' || path.back() == ' ')) {
            path.remove_suffix(1);
        }
        if (path.size() >= suffix_sv.size() && path.substr(path.size() - suffix_sv.size()) == suffix_sv) {
            result = parse_elf_at_base(static_cast<uintptr_t>(start));
            if (result.valid) break;
        }
    }
    std::fclose(fp);
    return result;
}

MappedElfView find_mapped_elf(const char *suffix) {
    PhdrSearch search{};
    search.suffix = suffix;
    dl_iterate_phdr(find_elf_phdr_cb, &search);
    if (search.result.valid) return search.result;
    return find_mapped_elf_via_proc_maps(suffix);
}

void *lookup_elf_symbol(const MappedElfView &view, const char *target_name) {
    if (!view.valid || target_name == nullptr) return nullptr;
    for (size_t i = 1; i < view.sym_count; ++i) {
        const Elf64_Sym &sym = view.symtab[i];
        if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0) continue;
        if (sym.st_name >= view.strsz) continue;
        if (std::strcmp(view.strtab + sym.st_name, target_name) == 0) {
            return reinterpret_cast<void *>(view.load_bias + static_cast<uintptr_t>(sym.st_value));
        }
    }
    return nullptr;
}

void *resolve_symbol(const MappedElfView &elf, const char *name) {
    void *sym = lookup_elf_symbol(elf, name);
    if (sym == nullptr) {
        sym = dlsym(RTLD_DEFAULT, name);
    }
    return sym;
}

void write_status_file(const char *state) {
    FILE *fp = std::fopen(kStatusPath, "w");
    if (fp == nullptr) return;
    std::fprintf(fp, "miemie-v1.0 %s pid=%d time=%lld start=%llu hw=%llu tilt=%llu noclip=%llu dropped=%llu frames=%llu peak=%llu corner_seen=%llu corner_rewrites=%llu corner_radius_calls=%llu noclip_runtime=%d noclip_flag=%d corner_start=%d corner_end=%d corner_damping=%d corner_response=%d style=%d\n",
                 state, getpid(), static_cast<long long>(time(nullptr)),
                 static_cast<unsigned long long>(g_start_calls.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_hw_rewrites.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_tilt_takeovers.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_icon_noclip_rewrites.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_dropped_frames.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_frames_applied.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_peak_envelope_x1000.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_corner_props_seen.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_corner_rewrites.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_corner_radius_calls.load(std::memory_order_relaxed)),
                 g_icon_no_clip_runtime.load(std::memory_order_relaxed),
                 g_icon_no_clip_flag_file.load(std::memory_order_relaxed),
                 g_last_corner_start_x100.load(std::memory_order_relaxed),
                 g_last_corner_end_x100.load(std::memory_order_relaxed),
                 g_last_corner_damping_x1000.load(std::memory_order_relaxed),
                 g_last_corner_response_ms.load(std::memory_order_relaxed),
                 g_style_runtime.load(std::memory_order_relaxed));
    std::fclose(fp);
}

bool read_icon_no_clip_flag() {
    char path[128];
    std::snprintf(path, sizeof(path), "/data/user/%u/com.miui.home/files/hyperchanger-icon-no-clip",
                  static_cast<unsigned>(getuid() / 100000));
    FILE *fp = std::fopen(path, "r");
    if (fp == nullptr) return false;
    const int ch = std::fgetc(fp);
    std::fclose(fp);
    return ch == '1';
}

int64_t monotonic_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL + static_cast<int64_t>(ts.tv_nsec) / 1000000LL;
}

// v0.5.3 patch B: nanosecond monotonic timestamps for animation start/frame
// times (ms truncation made 120Hz frame phases jitter by up to 1ms).
int64_t monotonic_ns() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

LaunchCurveConfig load_curve_config_from_disk() {
    LaunchCurveConfig cfg{};
    if (!hc_native_features_allowed()) return cfg;
    // v0.5.5: icon_no_clip is forced false at runtime; flag file is only
    // recorded for diagnostics and never enables corner rewriting.
    g_icon_no_clip_flag_file.store(read_icon_no_clip_flag() ? 1 : 0, std::memory_order_relaxed);
    cfg.icon_no_clip = false;
    g_icon_no_clip_runtime.store(0, std::memory_order_relaxed);
    FILE *fp = std::fopen(kConfigPath, "r");
    if (fp == nullptr) return cfg;

    char buf[160]{};
    const size_t n = std::fread(buf, 1, sizeof(buf) - 1, fp);
    std::fclose(fp);
    if (n == 0) return cfg;
    buf[n] = '\0';

    int tilt_flag = 1;
    int sys_flag = 0;
    int damping_x1000 = 820;
    int response_ms = 260;
    int tilt_deg_x10 = 80; // v0.5.4 patch E default 8.0 deg
    int tilt_env_x100 = 78;
    int corner_pct = 120;
    int max_dur_ms = 460;
    int vel_pct = 135;

    int disp_w = 0;
    int disp_h = 0;
    int style = 0; // v0.6.0 optional 12th field; old v2 payloads default Depth
    const int parsed_fields = std::sscanf(buf, "v2 %d %d %d %d %d %d %d %d %d %d %d %d",
                    &tilt_flag, &sys_flag, &damping_x1000, &response_ms,
                    &tilt_deg_x10, &tilt_env_x100, &corner_pct, &max_dur_ms, &vel_pct,
                    &disp_w, &disp_h, &style);
    if (parsed_fields >= 9) {
        cfg.enabled = true;
        cfg.tilt_enabled = (tilt_flag != 0);
        (void)sys_flag;
        cfg.use_system_spring = true; // v0.5.3 patch A: forced, ignore config flag
        (void)damping_x1000; (void)response_ms;
        // v0.5.3 patch A: damping/response stay at native values; the parsed
        // fields are format-compat only and never written back (see
        // parse_and_rewrite_sf_animation_params, now parse-only).
        cfg.tilt_max_rad = std::clamp(static_cast<float>(tilt_deg_x10) / 10.0f, 0.0f, 30.0f) * kPi / 180.0f;
        cfg.tilt_power = std::clamp(static_cast<float>(tilt_env_x100) / 100.0f, 0.30f, 2.00f);
        (void)corner_pct; cfg.corner_scale = 1.0f; // patch A: corners untouched
        cfg.max_duration_sec = std::clamp(static_cast<float>(max_dur_ms) / 1000.0f, 0.24f, 1.40f);
        (void)vel_pct; cfg.velocity_boost = 1.0f; // patch A: velocity untouched
        if (parsed_fields >= 11 && disp_w >= 400 && disp_h >= 600) {
            cfg.display_w = static_cast<float>(disp_w);
            cfg.display_h = static_cast<float>(disp_h);
        }
        // v0.6.0 style -> tilt params. Native spring/corners always kept;
        // genie/capsule are honest approximations via envelope/gain/depth.
        cfg.style = std::clamp(style, 0, 4);
        switch (cfg.style) {
            case 1: // iOS27 soft: gentler, longer plateau, flatter depth
                cfg.style_gain = 0.85f; cfg.style_cap_rad = 0.15f;
                cfg.env_rise_lo = 0.04f; cfg.env_rise_hi = 0.35f;
                cfg.env_fall_lo = 0.65f; cfg.env_fall_hi = 0.98f;
                cfg.size_fade_lo = 0.12f; cfg.size_fade_hi = 0.30f;
                cfg.depth_factor = 1.15f; cfg.hold_scale = 1.15f; break;
            case 2: // HyperOS system spring: near-native, only subtle tilt
                cfg.style_gain = 0.35f; cfg.style_cap_rad = 0.08f;
                cfg.env_rise_lo = 0.15f; cfg.env_rise_hi = 0.40f;
                cfg.env_fall_lo = 0.60f; cfg.env_fall_hi = 0.90f;
                cfg.size_fade_lo = 0.25f; cfg.size_fade_hi = 0.45f;
                cfg.depth_factor = 1.30f; cfg.hold_scale = 0.90f; break;
            case 3: // classic genie approx: early strong directional tilt
                cfg.style_gain = 1.35f; cfg.style_cap_rad = 0.22f;
                cfg.env_rise_lo = 0.00f; cfg.env_rise_hi = 0.18f;
                cfg.env_fall_lo = 0.55f; cfg.env_fall_hi = 0.90f;
                cfg.size_fade_lo = 0.08f; cfg.size_fade_hi = 0.26f;
                cfg.depth_factor = 0.85f; cfg.hold_scale = 0.95f; break;
            case 4: // iOS26 capsule approx: late, smooth, flatter
                cfg.style_gain = 0.60f; cfg.style_cap_rad = 0.12f;
                cfg.env_rise_lo = 0.20f; cfg.env_rise_hi = 0.50f;
                cfg.env_fall_lo = 0.80f; cfg.env_fall_hi = 1.00f;
                cfg.size_fade_lo = 0.30f; cfg.size_fade_hi = 0.55f;
                cfg.depth_factor = 1.30f; cfg.hold_scale = 1.10f; break;
            default: break; // 0 Depth: v0.5.4 patch E params
        }
        g_style_runtime.store(cfg.style, std::memory_order_relaxed);
        return cfg;
    }

    // Legacy "1" payload fallback.
    cfg.enabled = true;
    cfg.tilt_enabled = true;
    cfg.use_system_spring = true;
    cfg.tilt_max_rad = 8.0f * kPi / 180.0f; // patch E
    cfg.max_duration_sec = 0.55f;
    return cfg;
}

LaunchCurveConfig read_curve_config() {
    const int64_t now = monotonic_ms();
    const int64_t last = g_last_cfg_check_ms.load(std::memory_order_relaxed);
    if (now - last >= 300) {
        g_last_cfg_check_ms.store(now, std::memory_order_relaxed);
        const LaunchCurveConfig fresh = load_curve_config_from_disk();
        std::lock_guard<std::mutex> lock(g_cfg_mutex);
        g_cfg = fresh;
        return fresh;
    }
    std::lock_guard<std::mutex> lock(g_cfg_mutex);
    return g_cfg;
}

struct SpringProp {
    bool present = false;
    float start = 0.0f;
    float end = 0.0f;
    float velocity = 0.0f;
    float damping = 0.94f;
    float response = 0.34f;
};

struct ParsedSfAnim {
    SpringProp center_x;
    SpringProp center_y;
    SpringProp width;
    SpringProp height;
    SpringProp alpha;
    SpringProp corner;
    bool has_valid_icon_dim = false;
    bool icon_corners_zeroed = false;
    float valid_icon_width = 0.0f;
    float valid_icon_height = 0.0f;
    int tile_type = 0;
    int anim_type = 0;
    int anim_id = 0;
};

// Reads a libc++ std::string at `addr` safely (64-bit little-endian SSO layout).
std::string_view read_libcxx_string(const uint8_t *addr) {
    if (addr == nullptr) return {};
    const uint8_t tag = addr[0];
    if ((tag & 1U) == 0U) {
        const size_t len = static_cast<size_t>(tag >> 1U);
        if (len > 22) return {};
        return std::string_view(reinterpret_cast<const char *>(addr + 1), len);
    }
    size_t len = 0;
    const char *ptr = nullptr;
    std::memcpy(&len, addr + 8, sizeof(size_t));
    std::memcpy(&ptr, addr + 16, sizeof(const char *));
    if (ptr == nullptr || len > 128) return {};
    return std::string_view(ptr, len);
}

const uint8_t *rb_next(const uint8_t *node, const uint8_t *end_node) {
    const uint8_t *right = nullptr;
    std::memcpy(&right, node + 0x08, sizeof(right));
    if (right != nullptr) {
        node = right;
        while (true) {
            const uint8_t *left = nullptr;
            std::memcpy(&left, node + 0x00, sizeof(left));
            if (left == nullptr) break;
            node = left;
        }
        return node;
    }
    while (true) {
        const uint8_t *parent = nullptr;
        std::memcpy(&parent, node + 0x10, sizeof(parent));
        if (parent == nullptr) return end_node;
        const uint8_t *parent_left = nullptr;
        std::memcpy(&parent_left, parent + 0x00, sizeof(parent_left));
        if (parent_left == node) return parent;
        node = parent;
        if (node == end_node) return end_node;
    }
}

bool is_corner_key(std::string_view key) {
    return key.starts_with("corner") || key.starts_with("radius");
}

// Restricts corner-radius zeroing to 1x1 floating icon layers (animType == 1) so
// app windows (animType == 2), widgets, and super icons keep native rounded corners.
bool is_single_icon_layer(const ParsedSfAnim &anim) {
    if (anim.anim_type != 1) return false;
    float iw = 0.0f;
    float ih = 0.0f;
    if (anim.valid_icon_width > 1.0f && anim.valid_icon_height > 1.0f) {
        iw = anim.valid_icon_width;
        ih = anim.valid_icon_height;
    } else if (anim.width.present && anim.height.present) {
        iw = std::min(anim.width.start, anim.width.end);
        ih = std::min(anim.height.start, anim.height.end);
    } else {
        return false;
    }
    const float min_dim = std::min(iw, ih);
    const float max_dim = std::max(iw, ih);
    float max_icon_dim = 320.0f;
    if (anim.width.present && anim.height.present) {
        const float full_w = std::max(anim.width.start, anim.width.end);
        const float full_h = std::max(anim.height.start, anim.height.end);
        const float short_side = std::min(full_w, full_h);
        if (short_side >= 600.0f) {
            max_icon_dim = std::clamp(short_side * 0.26f, 260.0f, 440.0f);
        }
    }
    return min_dim >= 20.0f && max_dim <= max_icon_dim && max_dim <= min_dim * 1.25f;
}

// Verified offsets from device /system/lib64/libgui.so (writeToParcel @ 0x1d2cf0, setSpringAnimProperty @ 0x1d25c4):
//   SfAnimationParams + 0x10: std::map<std::string, sp<SpringAnimPropertySet>> (begin=+0x10, end=+0x18, size=+0x20)
//   SfAnimationParams + 0x28: std::map<std::string, float> (begin=+0x28, end=+0x30, size=+0x38)
//   SfAnimationParams + 0x40: animType (int32), +0x48: animId (int32)
//   SpringAnimPropertySet + 0x10: start, +0x14: end, +0x18: minVisible, +0x1c: velocity, +0x20: damping, +0x24: response
bool parse_and_rewrite_sf_animation_params(
    void *raw_params,
    const LaunchCurveConfig &cfg,
    ParsedSfAnim &out,
    bool rewrite_curve,
    bool zero_icon_corners) {
    if (raw_params == nullptr) return false;
    auto *base = static_cast<uint8_t *>(raw_params);

    const uint8_t *node = nullptr;
    std::memcpy(&node, base + 0x10, sizeof(node));
    const uint8_t *end_node = base + 0x18;
    uint32_t map_size = 0;
    std::memcpy(&map_size, base + 0x20, sizeof(map_size));
    std::memcpy(&out.anim_type, base + 0x40, sizeof(int));
    std::memcpy(&out.anim_id, base + 0x48, sizeof(int));

    if (node == nullptr || map_size == 0 || map_size > 64) return false;

    uint8_t *alpha_prop_ptr = nullptr;
    uint8_t *corner_ptrs[16]{};
    size_t corner_count = 0;
    uint32_t visited = 0;
    while (node != nullptr && node != end_node && visited < 64) {
        ++visited;
        const std::string_view key = read_libcxx_string(node + 0x20);
        uint8_t *prop_ptr = nullptr;
        std::memcpy(&prop_ptr, node + 0x38, sizeof(prop_ptr));

        if (prop_ptr != nullptr && !key.empty()) {
            SpringProp sp{};
            sp.present = true;
            std::memcpy(&sp.start, prop_ptr + 0x10, sizeof(float));
            std::memcpy(&sp.end, prop_ptr + 0x14, sizeof(float));
            std::memcpy(&sp.velocity, prop_ptr + 0x1c, sizeof(float));
            std::memcpy(&sp.damping, prop_ptr + 0x20, sizeof(float));
            std::memcpy(&sp.response, prop_ptr + 0x24, sizeof(float));

            const bool corner_key = is_corner_key(key);
            if (corner_key) {
                if (corner_count < 16) corner_ptrs[corner_count++] = prop_ptr;
                const uint64_t seen = g_corner_props_seen.fetch_add(1, std::memory_order_relaxed) + 1;
                g_last_corner_start_x100.store(static_cast<int>(sp.start * 100.0f), std::memory_order_relaxed);
                g_last_corner_end_x100.store(static_cast<int>(sp.end * 100.0f), std::memory_order_relaxed);
                g_last_corner_damping_x1000.store(static_cast<int>(sp.damping * 1000.0f), std::memory_order_relaxed);
                g_last_corner_response_ms.store(static_cast<int>(sp.response * 1000.0f), std::memory_order_relaxed);
                if (seen <= 3 || (seen % 20) == 0) {
                    __android_log_print(ANDROID_LOG_INFO, kTag,
                        "corner diag v1.0 key=%.*s start=%.2f end=%.2f damping=%.3f response=%.3f rewrite=0 noclip_runtime=0 seen=%llu",
                        static_cast<int>(key.size()), key.data(), sp.start, sp.end,
                        sp.damping, sp.response, static_cast<unsigned long long>(seen));
                }
            }

            // v0.5.5: rewrite_curve explicitly excludes corner/radius (and
            // alpha): those springs stay 100% native. Parse-only for all
            // properties; no damping/response/velocity/start/end writes.
            const bool rewrite_allowed = rewrite_curve && !corner_key && key != "alpha";
            (void)rewrite_allowed;

            if (key == "centerX") out.center_x = sp;
            else if (key == "centerY") out.center_y = sp;
            else if (key == "width") out.width = sp;
            else if (key == "height") out.height = sp;
            else if (key == "alpha") {
                out.alpha = sp;
                alpha_prop_ptr = prop_ptr;
            }
            else if (key == "cornerTLX" || key == "radius") out.corner = sp;
        }
        node = rb_next(node, end_node);
    }

    (void)alpha_prop_ptr; // v0.5.3 patch A: alpha spring untouched

    // Inspect extra float map (+0x28) to identify icon layers (`validIconWidth`).
    const uint8_t *fnode = nullptr;
    std::memcpy(&fnode, base + 0x28, sizeof(fnode));
    const uint8_t *fend = base + 0x30;
    uint32_t fmap_size = 0;
    std::memcpy(&fmap_size, base + 0x38, sizeof(fmap_size));
    if (fnode != nullptr && fmap_size > 0 && fmap_size <= 64) {
        uint32_t fvisited = 0;
        while (fnode != nullptr && fnode != fend && fvisited < 64) {
            ++fvisited;
            const std::string_view key = read_libcxx_string(fnode + 0x20);
            if (key == "validIconWidth" || key == "validIconHeight" || key == "tileType") {
                float val = 0.0f;
                std::memcpy(&val, fnode + 0x38, sizeof(float));
                if (key == "tileType") {
                    out.tile_type = static_cast<int>(val);
                } else if (val > 0.5f) {
                    out.has_valid_icon_dim = true;
                    if (key == "validIconWidth") out.valid_icon_width = val;
                    if (key == "validIconHeight") out.valid_icon_height = val;
                }
            }
            fnode = rb_next(fnode, fend);
        }
    }

    // v0.5.5: corner/radius untouched (no zeroing/scaling/setCornerRadius);
    // zero_icon_corners is forced off regardless of caller/config.
    zero_icon_corners = false;
    (void)zero_icon_corners;
    (void)corner_count;
    (void)corner_ptrs;
    (void)cfg;

    return out.center_x.present && out.center_y.present && out.width.present && out.height.present;
}

struct ActiveAnim {
    void *raw_sc = nullptr;
    ParsedSfAnim params{};
    LaunchCurveConfig curve{};
    int64_t start_ns = 0; // v0.5.3 patch B
    float full_w = 1080.0f;
    float full_h = 2400.0f;
    float display_w = 1080.0f;
    float display_h = 2400.0f;
    float icon_ref_w = 192.0f;
    float icon_ref_h = 192.0f;
    int tile_type = 0;
    bool is_open = true;
    bool is_icon_layer = false; // animType == 1 (executeIconAnim) vs animType == 2 (executeAppAnim)
    float norm_x = 0.0f;
    float norm_y = 0.0f; // v0.5.3 patch D: no forced center tilt
    float screen_depth = 2500.0f; // constant screen-space perspective depth D_screen = space_depth * scaleY
};

std::mutex g_anim_mutex;
std::vector<ActiveAnim> g_active_anims;
std::atomic<bool> g_worker_running{false};

float eval_spring_curve(float t_sec, float damping, float response_sec, float velocity_boost) {
    if (t_sec <= 0.0f) return 0.0f;
    const float d = std::clamp(damping, 0.40f, 1.40f);
    const float r = std::clamp(response_sec, 0.14f, 0.80f);
    const float omega0 = (2.0f * kPi) / r;
    const float v0 = (std::clamp(velocity_boost, 0.50f, 2.20f) - 1.0f) * 0.25f * omega0;

    float displacement = 0.0f;
    if (d < 0.999f) {
        const float omega_d = omega0 * std::sqrt(std::max(1.0f - d * d, 1e-5f));
        const float decay = std::exp(-d * omega0 * t_sec);
        const float c1 = -1.0f;
        const float c2 = (v0 - d * omega0) / omega_d;
        displacement = decay * (c1 * std::cos(omega_d * t_sec) + c2 * std::sin(omega_d * t_sec));
    } else if (d <= 1.001f) {
        const float decay = std::exp(-omega0 * t_sec);
        displacement = decay * (-1.0f + (v0 - omega0) * t_sec);
    } else {
        const float root = std::sqrt(std::max(d * d - 1.0f, 1e-5f));
        const float r1 = -omega0 * (d - root);
        const float r2 = -omega0 * (d + root);
        const float c2 = (v0 + r1) / (r2 - r1);
        const float c1 = -1.0f - c2;
        displacement = c1 * std::exp(r1 * t_sec) + c2 * std::exp(r2 * t_sec);
    }
    return std::clamp(1.0f + displacement, 0.0f, 1.35f);
}

// Applies only HyperOS 3D perspective rotation (`setSurfaceRotation`, dirty bit 0x4000)
// on top of the native SurfaceFlinger hardware SFAnimation, preserving superellipse
// rounded corners, blur, crop, and native SFAnimationListener Start/End delivery.
// Units verified statically in /system_ext/lib64/libsurfaceflinger.so (@ 0x700d44):
//   rot_x/rot_y/rot_z: radians (passed directly to sincosf)
//   cam_degree: degrees (45.0f -> tanf(cam_degree * pi / 360))
//   space_depth: perspective depth in pixels (M[3][2] = -1 / (space_depth * scaleY))
// Passing all zeros clears LayerSnapshot + 0x4d5 (hasRotate = false) in updateRotateState.
void reset_surface_rotation(void *tx_buf, void *raw_sc) {
    if (tx_buf == nullptr || raw_sc == nullptr || g_tx_set_surface_rotation == nullptr) return;
    void *sp_sc_storage = raw_sc;
    g_tx_set_surface_rotation(
        tx_buf, &sp_sc_storage,
        0.0f, 0.0f, 0.0f,
        0.0f, 0.0f,
        0.0f, 0.0f, 0.0f,
        0.0f, 0.0f);
}

void restore_layer_state(void *tx_buf, const ActiveAnim &a) {
    if (tx_buf == nullptr || a.raw_sc == nullptr) return;
    reset_surface_rotation(tx_buf, a.raw_sc);
}

void apply_tilt_3d_frame(void *tx_buf, const ActiveAnim &a, float p, float t_sec, float response_sec, bool is_done) {
    if (tx_buf == nullptr || a.raw_sc == nullptr || g_tx_set_surface_rotation == nullptr) return;
    if (is_done || !a.curve.tilt_enabled || a.curve.tilt_max_rad <= 0.0001f) {
        reset_surface_rotation(tx_buf, a.raw_sc);
        return;
    }

    const float clamped_p = std::clamp(p, 0.0f, 1.0f);

    // On open: blend spring + time (0.45/0.55) so 3D tilt stays visible as the window expands.
    // On exit: track spring progress cleanly so tilt finishes smoothly as the window lands.
    const float hold_dur = std::clamp(response_sec * (a.is_open ? 1.20f : 0.90f) * a.curve.hold_scale, 0.22f, 0.62f);
    const float t_norm = std::clamp(t_sec / hold_dur, 0.0f, 1.0f);
    const float u = a.is_open
        ? std::clamp(0.45f * clamped_p + 0.55f * t_norm, 0.0f, 1.0f)
        : std::clamp(0.75f * clamped_p + 0.25f * t_norm, 0.0f, 1.0f);

    // v0.5.4 patch E: wide-plateau envelope. Rise 0.08-0.28, full plateau
    // 0.28-0.72, fall 0.72-0.96 (smoothstep edges, C1 takeoff/landing).
    auto smooth01 = [](float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    };
    const float rise = smooth01((u - a.curve.env_rise_lo) /
        std::max(0.01f, a.curve.env_rise_hi - a.curve.env_rise_lo));
    const float fall = 1.0f - smooth01((u - a.curve.env_fall_lo) /
        std::max(0.01f, a.curve.env_fall_hi - a.curve.env_fall_lo));
    float envelope = std::min(rise, fall);

    // On exit, ease in only after clearing screen edges so full-screen borders never clip.
    if (!a.is_open) {
        const float edge_clear = std::clamp(clamped_p / 0.14f, 0.0f, 1.0f);
        envelope *= edge_clear * edge_clear * (3.0f - 2.0f * edge_clear);
    }

    // Current animated width & height. Fade 3D tilt smoothly to 0 identically on BOTH layers
    // below 18%..34% of full_h (patch E) so tilt finishes cleanly before reaching small icon scale.
    const float cur_w = std::max(40.0f, a.params.width.start + (a.params.width.end - a.params.width.start) * clamped_p);
    const float cur_h = std::max(40.0f, a.params.height.start + (a.params.height.end - a.params.height.start) * clamped_p);
    const float h_frac = cur_h / std::max(a.full_h, 1.0f);
    const float size_fade = std::clamp((h_frac - a.curve.size_fade_lo) /
        std::max(0.01f, a.curve.size_fade_hi - a.curve.size_fade_lo), 0.0f, 1.0f); // v0.6.0 style size fade
    envelope *= size_fade * size_fade * (3.0f - 2.0f * size_fade);

    if (envelope <= 0.0005f) {
        reset_surface_rotation(tx_buf, a.raw_sc);
        return;
    }

    const float dir = a.is_open ? 1.0f : -1.0f;
    // Cap effective angles and keep screen_depth >= 1.05 * display_h (~2780px) so even a 4x
    // transient scaleY lag between worker and SurfaceFlinger stays strictly w' > 0.30 (zero spikes).
    // v0.5.4 patch E: 1.15x gain, hard cap 0.18 rad both axes.
    const float eff_x = std::min(a.curve.tilt_max_rad * a.curve.style_gain, a.curve.style_cap_rad);
    const float eff_y = std::min(a.curve.tilt_max_rad * a.curve.style_gain, a.curve.style_cap_rad);
    const float rot_x = -dir * a.norm_y * envelope * eff_x;
    const float rot_y = dir * a.norm_x * envelope * eff_y;

    // Exact scaleY equations verified statically in /system_ext/lib64/libsurfaceflinger.so:
    //   - executeAppAnim  (@ 0x411558..0x411598 & 0x411690):
    //       scaleX = scaleY = max(cur_w / display_w, cur_h / display_h)
    //     (On portrait phones, cur_w / display_w exceeds cur_h / display_h by 8%..120% throughout
    //      the morph; dividing by cur_h/display_h alone caused the 10%..25% bottom-edge peek!)
    //   - executeIconAnim (@ 0x4106cc..0x4106f4 & 0x4108e0):
    //       scaleX = scaleY = (tileType == 0) ? (cur_h / validIconHeight) : (cur_w / validIconWidth)
    // Matching both formulas identically guarantees M[3][2] = -1 / screen_depth on BOTH layers.
    float est_scale_y = 1.0f;
    if (a.is_icon_layer) {
        est_scale_y = (a.tile_type == 0)
            ? std::max(0.10f, cur_h / std::max(a.icon_ref_h, 40.0f))
            : std::max(0.10f, cur_w / std::max(a.icon_ref_w, 40.0f));
    } else {
        const float sx = cur_w / std::max(a.display_w, 100.0f);
        const float sy = cur_h / std::max(a.display_h, 100.0f);
        est_scale_y = std::max(0.06f, std::max(sx, sy));
    }
    const float dyn_space_depth = a.screen_depth * a.curve.depth_factor / est_scale_y; // v0.6.0 style depth

    // v0.5.4 patch F: diagnostics counters (frames applied, peak envelope).
    g_frames_applied.fetch_add(1, std::memory_order_relaxed);
    {
        const uint64_t peak = static_cast<uint64_t>(envelope * 1000.0f);
        uint64_t prev = g_peak_envelope_x1000.load(std::memory_order_relaxed);
        while (peak > prev && !g_peak_envelope_x1000.compare_exchange_weak(
                   prev, peak, std::memory_order_relaxed)) {}
    }
    void *sp_sc_storage = a.raw_sc;
    // Patch F: perspective depth retained (dyn_space_depth above), native corners.
    g_tx_set_surface_rotation(
        tx_buf, &sp_sc_storage,
        rot_x, rot_y, 0.0f,
        0.0f, 0.0f,
        0.0f, 0.0f, 0.0f,
        45.0f, dyn_space_depth);
}

void *anim_worker_thread(void *) {
    alignas(16) uint8_t tx_buf[1024]{};
    g_tx_ctor(tx_buf);

    // v0.5.3 patch B: absolute-time 120Hz schedule. Deadlines advance by a
    // fixed period from a monotonic anchor (clock_nanosleep TIMER_ABSTIME),
    // so per-frame work does not accumulate drift the way relative usleep
    // did. If a frame overruns its deadline, missed frames are dropped
    // (counted in g_dropped_frames) and the schedule resyncs to the next
    // future slot instead of bursting catch-up transactions.
    constexpr int64_t kFramePeriodNs = 1000000000LL / 120; // 8333333 ns
    int64_t next_deadline_ns = monotonic_ns(); // first frame immediate

    while (true) {
        std::vector<ActiveAnim> completed;
        bool has_work = false;
        {
            // Patch C lock order: g_anim_mutex -> g_tx_mutex. Holding both
            // across frame mutation + apply() means a concurrent cancel/
            // restore (which takes the same order) can never interleave a
            // flatten between our rotation write and its apply, and our
            // stale frame can never overwrite a cancel's flatten.
            // apply(synchronous=false, one_way=true) is async; no original
            // SFAnimation function is called under either lock.
            std::lock_guard<std::mutex> anim_lock(g_anim_mutex);
            if (g_active_anims.empty()) {
                g_worker_running.store(false, std::memory_order_release);
                break;
            }
            has_work = true;
            std::lock_guard<std::mutex> tx_lock(g_tx_mutex);
            const int64_t frame_ns = monotonic_ns();
            auto it = g_active_anims.begin();
            while (it != g_active_anims.end()) {
                const float t_sec = static_cast<float>(
                    std::max<int64_t>(0, frame_ns - it->start_ns)) / 1.0e9f;
                // Patch A: always native spring params (use_system_spring
                // is forced true; keep the branch for format clarity).
                const float d = it->curve.use_system_spring ? it->params.width.damping : it->curve.damping;
                const float r = it->curve.use_system_spring ? it->params.width.response : it->curve.response_sec;
                const float v = it->curve.use_system_spring ? 1.0f : it->curve.velocity_boost;
                const float p = eval_spring_curve(t_sec, d, r, v);
                const float p_next = eval_spring_curve(
                    t_sec + static_cast<float>(kFramePeriodNs) / 1.0e9f, d, r, v);
                const float effective_max_dur = std::max(it->curve.max_duration_sec, r * 1.65f);
                const float hold_dur = std::clamp(r * (it->is_open ? 1.20f : 0.90f), 0.22f, 0.54f);
                const bool settled = (std::fabs(1.0f - p) < 0.002f && std::fabs(p_next - p) < 0.0012f && t_sec >= hold_dur);
                const bool done = settled || (t_sec >= effective_max_dur);
                apply_tilt_3d_frame(tx_buf, *it, done ? 1.0f : p, t_sec, r, done);
                if (done) {
                    completed.push_back(*it);
                    it = g_active_anims.erase(it);
                } else {
                    ++it;
                }
            }
            g_tx_apply(tx_buf, false, true);
            g_tx_clear(tx_buf);
        } // tx_lock, then anim_lock released (reverse of acquisition)

        for (auto &c : completed) {
            if (g_dec_strong != nullptr && c.raw_sc != nullptr) {
                g_dec_strong(c.raw_sc, &g_started);
            }
        }
        if (!has_work) break;

        // Advance to next absolute slot; drop (do not replay) missed slots.
        next_deadline_ns += kFramePeriodNs;
        const int64_t now_ns = monotonic_ns();
        if (next_deadline_ns <= now_ns) {
            const int64_t missed = (now_ns - next_deadline_ns) / kFramePeriodNs + 1;
            g_dropped_frames.fetch_add(static_cast<uint64_t>(missed),
                                       std::memory_order_relaxed);
            next_deadline_ns += missed * kFramePeriodNs; // first future slot
        }
        struct timespec deadline_ts{};
        deadline_ts.tv_sec = static_cast<time_t>(next_deadline_ns / 1000000000LL);
        deadline_ts.tv_nsec = static_cast<long>(next_deadline_ns % 1000000000LL);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline_ts, nullptr) != 0) {
            if (monotonic_ns() >= next_deadline_ns) break; // EINTR past deadline
        }
    }

    g_tx_clear(tx_buf);
    return nullptr;
}

void ensure_worker_started() {
    if (g_worker_running.exchange(true, std::memory_order_acq_rel)) return;
    pthread_t th{};
    if (pthread_create(&th, nullptr, anim_worker_thread, nullptr) == 0) {
        pthread_detach(th);
    } else {
        g_worker_running.store(false, std::memory_order_release);
    }
}

void cancel_active_for(void *tx, void *raw_sc) {
    if (raw_sc == nullptr) return;
    std::vector<ActiveAnim> removed;
    {
        std::lock_guard<std::mutex> lock(g_anim_mutex);
        auto it = g_active_anims.begin();
        while (it != g_active_anims.end()) {
            if (it->raw_sc == raw_sc) {
                removed.push_back(*it);
                it = g_active_anims.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (!removed.empty()) {
        {
            // Patch C: g_anim_mutex already released; take g_tx_mutex alone
            // (never the reverse order) to serialize the flatten writes on
            // the caller's transaction against worker frame applies.
            std::lock_guard<std::mutex> tx_lock(g_tx_mutex);
            for (auto &r : removed) {
                restore_layer_state(tx, r);
            }
        }
        for (auto &r : removed) {
            if (g_dec_strong != nullptr && r.raw_sc != nullptr) {
                g_dec_strong(r.raw_sc, &g_started);
            }
        }
    }
}

void cancel_active_by_anim_id(int anim_id) {
    if (anim_id <= 0) return;
    std::vector<ActiveAnim> removed;
    {
        std::lock_guard<std::mutex> lock(g_anim_mutex);
        auto it = g_active_anims.begin();
        while (it != g_active_anims.end()) {
            if (it->params.anim_id == anim_id) {
                removed.push_back(*it);
                it = g_active_anims.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (!removed.empty() && g_tx_ctor != nullptr && g_tx_clear != nullptr && g_tx_apply != nullptr) {
        alignas(16) uint8_t tx_buf[1024]{};
        g_tx_ctor(tx_buf);
        {
            // Patch C: serialize restore+apply against worker frames.
            std::lock_guard<std::mutex> tx_lock(g_tx_mutex);
            for (auto &r : removed) {
                restore_layer_state(tx_buf, r);
            }
            g_tx_apply(tx_buf, false, true);
            g_tx_clear(tx_buf);
        }
    }
    for (auto &r : removed) {
        if (g_dec_strong != nullptr && r.raw_sc != nullptr) {
            g_dec_strong(r.raw_sc, &g_started);
        }
    }
}

void hooked_on_sf_anim_status(void *listener, int status, int anim_id) {
    // status == 0 is End in HyperOS 4 (verified statically in libapp_launcher.so @ 0x74c7a0).
    // Immediately cancel and flatten 3D rotation when SF ends the animation so our async worker
    // never applies a stale dyn_space_depth after SF resets scaleY to 1.0.
    if (status == 0) {
        cancel_active_by_anim_id(anim_id);
    }
    if (g_orig_on_sf_status != nullptr) {
        g_orig_on_sf_status(listener, status, anim_id);
    }
}

void *hooked_start_sf_animation(void *tx, const void *sp_sc, const void *sp_params) {
    const uint64_t calls = g_start_calls.fetch_add(1, std::memory_order_relaxed) + 1;
    const LaunchCurveConfig cfg = read_curve_config();
    if ((!cfg.enabled && !cfg.icon_no_clip) || sp_sc == nullptr || sp_params == nullptr) {
        return g_orig_start_sf(tx, sp_sc, sp_params);
    }

    void *raw_sc = *static_cast<void *const *>(sp_sc);
    void *raw_params = *static_cast<void *const *>(sp_params);
    if (raw_sc == nullptr || raw_params == nullptr) {
        return g_orig_start_sf(tx, sp_sc, sp_params);
    }

    ParsedSfAnim parsed{};
    // v0.5.3 patch A: parse-only; native SpringAnimPropertySet (damping/
    // response/alpha/corner) is left exactly as the system set it. Only the
    // setSurfaceRotation tilt layer is added on top.
    const bool parsed_ok = parse_and_rewrite_sf_animation_params(
        raw_params, cfg, parsed, cfg.enabled, cfg.icon_no_clip);
    // Patch A: no setCornerRadius call; corners stay native.
    if (!cfg.enabled || !parsed_ok) {
        return g_orig_start_sf(tx, sp_sc, sp_params);
    }

    const float dw = std::fabs(parsed.width.end - parsed.width.start);
    const float dh = std::fabs(parsed.height.end - parsed.height.start);
    const bool is_open = parsed.width.end > parsed.width.start;
    // Verified statically in /system_ext/lib64/libsurfaceflinger.so (executeSFAnimation @ 0x40ff28):
    //   animType == 1 -> LayerSnapshot::executeIconAnim (scaleY = cur_h / validIconHeight)
    //   animType == 2 -> LayerSnapshot::executeAppAnim  (scaleY = cur_h / full_h)
    const bool is_icon_layer = (parsed.anim_type == 1);
    const bool is_app_or_icon_anim = (parsed.anim_type == 1 || parsed.anim_type == 2);

    // Always invoke the real SurfaceFlinger hardware animation first!
    void *result = g_orig_start_sf(tx, sp_sc, sp_params);
    g_hw_rewrites.fetch_add(1, std::memory_order_relaxed);

    // Apply constant screen-space perspective depth (dyn_space_depth = D_screen / est_scale_y)
    // to BOTH app (animType == 2) and icon (animType == 1) layers so:
    //   - Both layers share the exact same M[3][2] = -1 / D_screen (zero icon overhang), AND
    //   - D_screen stays ~1750px even when cur_h shrinks to icon size (zero w'->0 spikes).
    const bool use_3d_tilt = is_app_or_icon_anim &&
        cfg.tilt_enabled && cfg.tilt_max_rad > 0.001f &&
        dw >= 120.0f && dh >= 120.0f &&
        g_tx_ctor != nullptr && g_tx_clear != nullptr &&
        g_tx_apply != nullptr && g_tx_set_surface_rotation != nullptr;

    if (!use_3d_tilt) {
        if (calls <= 3 || (calls % 10) == 0) write_status_file("active-hw");
        return result;
    }

    cancel_active_for(tx, raw_sc);

    ActiveAnim anim{};
    anim.raw_sc = raw_sc;
    anim.params = parsed;
    anim.curve = cfg;
    anim.start_ns = monotonic_ns(); // patch B
    anim.full_w = std::max(parsed.width.start, parsed.width.end);
    anim.full_h = std::max(parsed.height.start, parsed.height.end);
    const float cfg_dw = (cfg.display_w >= 400.0f) ? cfg.display_w : anim.full_w;
    const float cfg_dh = (cfg.display_h >= 600.0f) ? cfg.display_h : anim.full_h;
    const float cand_dw = std::max(anim.full_w, cfg_dw);
    const float cand_dh = std::max(anim.full_h, cfg_dh);
    float prev_dw = g_display_w.load(std::memory_order_relaxed);
    while (cand_dw > prev_dw &&
           !g_display_w.compare_exchange_weak(prev_dw, cand_dw, std::memory_order_relaxed)) {
    }
    float prev_dh = g_display_h.load(std::memory_order_relaxed);
    while (cand_dh > prev_dh &&
           !g_display_h.compare_exchange_weak(prev_dh, cand_dh, std::memory_order_relaxed)) {
    }
    // Use orientation-matched display dimensions (handles portrait & landscape cleanly).
    const float short_side = std::min(g_display_w.load(std::memory_order_relaxed), g_display_h.load(std::memory_order_relaxed));
    const float long_side = std::max(g_display_w.load(std::memory_order_relaxed), g_display_h.load(std::memory_order_relaxed));
    const bool landscape = anim.full_w > anim.full_h;
    anim.display_w = std::max(anim.full_w, landscape ? long_side : short_side);
    anim.display_h = std::max(anim.full_h, landscape ? short_side : long_side);
    anim.is_open = is_open;
    anim.is_icon_layer = is_icon_layer;
    anim.tile_type = parsed.tile_type;
    anim.icon_ref_w = (parsed.valid_icon_width > 40.0f)
        ? parsed.valid_icon_width
        : std::min(parsed.width.start, parsed.width.end);
    anim.icon_ref_h = (parsed.valid_icon_height > 40.0f)
        ? parsed.valid_icon_height
        : std::min(parsed.height.start, parsed.height.end);
    anim.screen_depth = std::max(anim.display_h, 2000.0f) * 1.05f;

    const float icon_cx = anim.is_open ? parsed.center_x.start : parsed.center_x.end;
    const float icon_cy = anim.is_open ? parsed.center_y.start : parsed.center_y.end;
    const float raw_nx = std::clamp((icon_cx - anim.full_w * 0.5f) / std::max(1.0f, anim.full_w * 0.5f), -1.0f, 1.0f);
    const float raw_ny = std::clamp((icon_cy - anim.full_h * 0.5f) / std::max(1.0f, anim.full_h * 0.5f), -1.0f, 1.0f);
    // v0.5.3 patch D: continuous axis mapping. The old boost_axis had a
    // deadzone then jumped 0 -> 0.45 at |v|=0.08 (visible tilt snap between
    // neighbouring icons). Signed pow is continuous through 0, boosts
    // mid-screen icons (0.25->0.38, 0.5->0.61) and reaches exactly 1 at the
    // edge. Center icons now get ~0 tilt: no forced ny=0.55 fallback.
    auto boost_axis = [](float v) -> float {
        const float av = std::clamp(std::fabs(v), 0.0f, 1.0f);
        return std::copysign(std::pow(av, 0.70f), v);
    };
    const float nx = boost_axis(raw_nx);
    const float ny = boost_axis(raw_ny);
    anim.norm_x = nx;
    anim.norm_y = ny;

    if (g_inc_strong != nullptr) {
        g_inc_strong(raw_sc, &g_started);
    }

    // Ensure initial 3D rotation starts cleanly at 0 in this Transaction.
    {
        // Patch C: serialize against worker frame applies (tx lock alone;
        // g_anim_mutex is taken afterwards for the push, never nested here).
        std::lock_guard<std::mutex> tx_lock(g_tx_mutex);
        reset_surface_rotation(tx, raw_sc);
    }

    {
        std::lock_guard<std::mutex> lock(g_anim_mutex);
        // Lock phase, spring timing & direction to any co-launched sibling layer (app <-> icon) within 60ms.
        for (const auto &existing : g_active_anims) {
            if (existing.is_open == anim.is_open &&
                std::llabs(anim.start_ns - existing.start_ns) <= 60LL * 1000000LL) {
                anim.start_ns = existing.start_ns;
                anim.norm_x = existing.norm_x;
                anim.norm_y = existing.norm_y;
                anim.params.width.damping = existing.params.width.damping;
                anim.params.width.response = existing.params.width.response;
                anim.params.height.velocity = existing.params.height.velocity;
                break;
            }
        }
        g_active_anims.push_back(anim);
    }
    ensure_worker_started();
    g_tilt_takeovers.fetch_add(1, std::memory_order_relaxed);
    if (calls <= 3 || (calls % 10) == 0) write_status_file("active-tilt3d");
    return result;
}

void *hooked_adjust_sf_animation(void *tx, const void *sp_sc, const void *sp_params) {
    void *raw_sc = (sp_sc != nullptr) ? *static_cast<void *const *>(sp_sc) : nullptr;
    if (raw_sc != nullptr) {
        cancel_active_for(tx, raw_sc);
    }
    const LaunchCurveConfig cfg = read_curve_config();
    if ((cfg.enabled || cfg.icon_no_clip) && sp_params != nullptr) {
        void *raw_params = *static_cast<void *const *>(sp_params);
        if (raw_params != nullptr) {
            ParsedSfAnim dummy{};
            parse_and_rewrite_sf_animation_params(
                raw_params, cfg, dummy, cfg.enabled, cfg.icon_no_clip);
        }
    }
    return g_orig_adjust_sf(tx, sp_sc, sp_params);
}

void *hooked_stop_sf_animation(void *tx, const void *sp_sc, int anim_id) {
    if (sp_sc != nullptr) {
        void *raw_sc = *static_cast<void *const *>(sp_sc);
        cancel_active_for(tx, raw_sc);
    }
    return g_orig_stop_sf(tx, sp_sc, anim_id);
}

} // namespace

namespace {
std::atomic<bool> g_hook_retry_started{false};

bool try_hook_libgui(HookFn hook_func) {
    if (hook_func == nullptr) return false;
    if (g_started.load(std::memory_order_acquire)) return true;

    std::lock_guard<std::mutex> lock(g_init_mutex);
    if (g_started.load(std::memory_order_acquire)) return true;

    const MappedElfView gui_elf = find_mapped_elf("/libgui.so");
    const MappedElfView utils_elf = find_mapped_elf("/libutils.so");
    if (!gui_elf.valid) {
        static std::atomic<bool> waiting_written{false};
        if (!waiting_written.exchange(true)) write_status_file("loaded-waiting-libgui");
        return false;
    }

    void *sym_start = resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction16startSFAnimationERKNS_2spINS_14SurfaceControlEEERKNS2_INS_3gui17SfAnimationParamsEEE");
    void *sym_adjust = resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction17adjustSFAnimationERKNS_2spINS_14SurfaceControlEEERKNS2_INS_3gui17SfAnimationParamsEEE");
    void *sym_stop = resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction15stopSFAnimationERKNS_2spINS_14SurfaceControlEEEi");
    void *sym_on_status = resolve_symbol(gui_elf,
        "_ZN7android19SFAnimationListener19onSFAnimationStatusEii");

    g_tx_ctor = reinterpret_cast<TxCtorFn>(resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11TransactionC1Ev"));
    g_tx_clear = reinterpret_cast<TxClearFn>(resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction5clearEv"));
    g_tx_set_surface_rotation = reinterpret_cast<TxSetSurfaceRotationFn>(resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction18setSurfaceRotationERKNS_2spINS_14SurfaceControlEEEffffffffff"));
    g_tx_set_corner_radius = nullptr; // v0.5.5: never resolved/called, native corners
    g_tx_apply = reinterpret_cast<TxApplyFn>(resolve_symbol(gui_elf,
        "_ZN7android21SurfaceComposerClient11Transaction5applyEbb"));

    g_inc_strong = reinterpret_cast<RefIncStrongFn>(resolve_symbol(utils_elf,
        "_ZNK7android7RefBase9incStrongEPKv"));
    g_dec_strong = reinterpret_cast<RefDecStrongFn>(resolve_symbol(utils_elf,
        "_ZNK7android7RefBase9decStrongEPKv"));

    if (sym_start == nullptr) {
        write_status_file("missing-start");
        return true;
    }

    if (hook_func(sym_start, reinterpret_cast<void *>(hooked_start_sf_animation),
                  reinterpret_cast<void **>(&g_orig_start_sf)) != 0 || g_orig_start_sf == nullptr) {
        write_status_file("hook-failed");
        return true;
    }
    if (sym_adjust != nullptr) {
        hook_func(sym_adjust, reinterpret_cast<void *>(hooked_adjust_sf_animation),
            reinterpret_cast<void **>(&g_orig_adjust_sf));
    }
    if (sym_stop != nullptr) {
        hook_func(sym_stop, reinterpret_cast<void *>(hooked_stop_sf_animation),
            reinterpret_cast<void **>(&g_orig_stop_sf));
    }
    if (sym_on_status != nullptr) {
        hook_func(sym_on_status, reinterpret_cast<void *>(hooked_on_sf_anim_status),
            reinterpret_cast<void **>(&g_orig_on_sf_status));
    }

    g_started.store(true, std::memory_order_release);
    write_status_file("hooked");
    __android_log_print(ANDROID_LOG_INFO, kTag,
        "Hooked libgui.so SFAnimation + 3D setSurfaceRotation via ELF phdr (start=%p rot3d=%p)",
        sym_start, reinterpret_cast<void *>(g_tx_set_surface_rotation));
    return true;
}

void *hook_retry_worker(void *arg) {
    auto hook_func = reinterpret_cast<HookFn>(arg);
    for (int i = 0; i < 100; ++i) {
        if (try_hook_libgui(hook_func)) break;
        usleep(100000);
    }
    return nullptr;
}
} // namespace

void start_home_launch_tilt(HookFn hook_func) {
    if (hook_func == nullptr) return;
    if (try_hook_libgui(hook_func)) return;
    if (!g_hook_retry_started.exchange(true)) {
        pthread_t thread{};
        if (pthread_create(&thread, nullptr, hook_retry_worker, reinterpret_cast<void *>(hook_func)) == 0) {
            pthread_detach(thread);
        } else {
            g_hook_retry_started.store(false);
        }
    }
}
