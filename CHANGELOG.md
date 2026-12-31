# 更新日志

## HyperMiemie V1.0（2027-01-01）

- 安装包：见 GitHub Release `v1.0`（HyperMiemie-v1.0.apk / .zip），仓库 `release/` 内附 Base64 备份与校验值

首个正式版。项目名定为 **HyperMiemie**（versionName 1.0 / versionCode 100）。

- 主题三选项：跟随系统 / 浅色 / 深色（持久化，切换即时生效）
- 液态玻璃设置页：半透明毛玻璃卡片 + 顶部高光渐变 + 明亮内描边（轻量自绘近似，无真实背景采样/折射）
- 设置页「关于」标注原项目 HyperChanger 并给出 GitHub 地址：https://github.com/ColdP/HyperChanger
- 五种动画风格：Depth 倾斜 / iOS27 柔和 / HyperOS 系统弹簧 / 经典精灵（近似）/ iOS26 胶囊（近似）
- 谷歌风小羊图标（自适应 + monochrome 主题图标），Meta 风设置页层级
- 原生圆角/弹簧完全保留：不改写 corner/radius/alpha 的弹簧参数，修复有时打开应用圆角很小的问题
- 功耗整改：240Hz → 120Hz 绝对时间调度、事务互斥、轴映射连续化、包络宽平台；真机充电恢复正常
- 打包规范：.so STORED + 16384 对齐、extractNativeLibs=false、java/native_init、scope=system+com.miui.home、静态 STL
- 许可证：AGPL-3.0-or-later，附完整源码（HyperChanger 精简二改，仅开合倾斜）

### 此前迭代（摘要）

- v0.6.1 深色模式（跟随系统）
- v0.6.0 动画风格选择
- v0.5.7 谷歌风图标；v0.5.6 Meta 风格外观；v0.5.5 原生圆角 + 外观重做
- v0.5.4 倾斜强度/包络 + 原生圆角诊断；v0.5.3 原生弹簧/绝对 120Hz/事务互斥/映射连续化
- v0.5.2 降频 120Hz；v0.5.1 修复 .so 压缩/java_init/system 作用域后真机首次生效
- v0.5.0 完整搬运原项目源码路径、静态 STL 修复缺失 libc++_shared
- v0.4.x 精简二改起步（配置 su -M 等问题排查）
- v0.1–v0.3.1 Java 层方案（HyperOS 4 原生桌面无法 Hook，已弃用）
