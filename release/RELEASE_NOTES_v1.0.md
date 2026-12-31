# HyperMiemie V1.0 更新日志

首个正式版（versionName 1.0 / versionCode 100）。下载下方 `HyperMiemie-v1.0.apk` 安装，或下载 `HyperMiemie-v1.0.zip`（内含 APK + README）。

## 新增 / 改进
- 主题三选项：跟随系统 / 浅色 / 深色（持久化，切换即时生效）
- 液态玻璃设置页：半透明毛玻璃卡片 + 顶部高光渐变 + 明亮内描边（轻量自绘近似，无真实背景采样/折射）
- 五种动画风格：Depth 倾斜 / iOS27 柔和 / HyperOS 系统弹簧 / 经典精灵（近似）/ iOS26 胶囊（近似）
- 谷歌风小羊图标（自适应 + monochrome 主题图标），Meta 风设置页层级
- 设置页「关于」标注原项目 HyperChanger 并给出 GitHub 地址：https://github.com/ColdP/HyperChanger

## 修复
- 原生圆角/弹簧完全保留：不改写 corner/radius/alpha 弹簧参数，修复有时打开应用圆角很小
- 功耗整改：240Hz → 120Hz 绝对时间调度、事务互斥、轴映射连续化、包络宽平台；真机充电恢复正常

## 使用
1. 安装 APK，LSPosed 启用，作用域勾选 system + com.miui.home
2. 重启手机一次（原生库在 zygote 加载；之后改角度/风格只需重启桌面）
3. 打开设置页选风格/角度/主题，点「应用并重启桌面」

回滚：LSPosed 禁用模块 + 重启桌面（或重启手机）。

## 校验
- HyperMiemie-v1.0.apk SHA-256: f3337d2b8cb90f60b945f230bb8cc282dc4caed19be86f7108fc90249fd84aa0
- HyperMiemie-v1.0.zip SHA-256: c9d1a478f044599a956a1b1975bd5e92380dad83f995a1dab6804d596b5bad23

## 许可证
AGPL-3.0-or-later。HyperChanger 精简二改，仅保留应用开合倾斜功能。原项目：https://github.com/ColdP/HyperChanger
