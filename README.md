# HyperMiemie

咩咩倾斜动画：为 Xiaomi HyperOS 4 桌面带来 iOS 风格的应用开合倾斜动画的 LSPosed 模块（原生 SurfaceFlinger SFAnimation 倾斜层）。

## 下载

安装包见 [GitHub Release v1.0](https://github.com/kihuheso463-blip/HyperMeimei./releases/tag/v1.0)：`HyperMiemie-v1.0.apk` / `HyperMiemie-v1.0.zip`。更新日志见 [CHANGELOG.md](CHANGELOG.md)。

## 功能

- 应用打开/关闭时窗口 3D 透视倾斜（`setSurfaceRotation` 逐帧倾斜包络）
- 五种动画风格：Depth 倾斜 / iOS27 柔和 / HyperOS 系统弹簧 / 经典精灵（近似）/ iOS26 胶囊（近似）
  - 说明：本模块只有 Surface 倾斜层，精灵/胶囊为参数近似，非真实形变
- 倾斜角度可调（默认 8°），开关可控
- 主题三选项：跟随系统 / 浅色 / 深色，液态玻璃风格设置页
  - 液态玻璃为半透明卡片 + 高光渐变 + 内描边的轻量自绘近似，无真实背景采样/折射
- 系统原生弹簧与圆角完全保留，不改写 damping/response/velocity/alpha/corner
- 120Hz 绝对时间调度（`clock_nanosleep` TIMER_ABSTIME），动画结束线程退出，空闲不唤醒

## 使用

1. 安装 APK，在 LSPosed 中启用模块，作用域勾选「系统框架（system）」+「系统桌面（com.miui.home）」
2. 重启手机一次（原生库在 zygote 加载；之后改角度/风格只需重启桌面）
3. 打开 HyperMiemie 设置页，选风格/角度/主题，点「应用并重启桌面」
4. 检查状态应见 `miemie-v1.0` 及所选 `style=`

回滚：LSPosed 禁用模块 + 重启桌面（或重启手机）。

## 兼容与风险

- 目标环境：Xiaomi 15 / HyperOS 4（Android 17 级别）、LSPosed API 102、arm64
- 依赖 libgui 私有符号与 `SfAnimationParams` 结构布局，系统更新后可能失效或导致桌面异常；请保留回滚手段
- 动画瑕疵与原项目同源，属已知问题

## 原项目 / Upstream

本项目是 **HyperChanger** 的精简二改，仅保留应用开合倾斜功能，移除了控制中心/锁屏/Dock 等其余功能入口。

- 原项目：[ColdP/HyperChanger](https://github.com/ColdP/HyperChanger)
- 液态玻璃效果思路参考 GitHub 液态玻璃项目（backdrop blur / rim lighting），轻量自绘，未复制其代码

## 许可证

GNU Affero General Public License v3.0 or later（AGPL-3.0-or-later），见 [LICENSE](LICENSE) 与 [NOTICE](NOTICE)。第三方组件保留其原有许可证与版权声明。

## 更新日志

见 [CHANGELOG.md](CHANGELOG.md)。
