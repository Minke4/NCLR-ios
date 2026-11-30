# NCLR / DualSense 第一版

上游 https://github.com/NativeCraftLauncherRust/NCLR ；补丁基线 https://github.com/Minke4/NCLR-ios/commit/b2c03799eca5e35a1e262e3266e11948f8a3c5f4 。整包已含修改，不要再应用补丁。若使用单独补丁，在干净的上述基线上运行 `git apply --check NCLR-DualSense.patch && git apply NCLR-DualSense.patch`。

## 构建完整游戏版（macOS）
按仓库 `.github/workflows/ios-build.yml` 使用 Xcode 27、Rust 1.100.0 和 `aarch64-apple-ios` target。不要用 `ios/build-launcher.sh`，那是没有游戏引擎的旧壳。在仓库根目录执行：

```bash
export HORIZON_DIR="$(mktemp -d)/horizon"
bash scripts/prepare-horizon.sh
(cd "$HORIZON_DIR" && IPHONEOS_DEPLOYMENT_TARGET=15.0 cargo build -p horizon-ios --target aarch64-apple-ios --profile fast)
PROFILE=fast INFO_PLIST="$PWD/ios/Info-launcher.plist" WASM_STD_DIR="$PWD/ios/wasm-std" RESOURCE_DIR='' SHIP_BUNDLE='' IPA_NAME=NCLR-DualSense-unsigned.ipa bash ios/build.sh
```

产物在 `dist/`，需自行签名。仓库不带 Minecraft 游戏资源。Rust 静态库和 iOS 外壳必须一起重编，不能只替换按钮或重新签名。

## 连接测试（未实机验证）
先关闭 NCLR 原有的**手机**陀螺仪，让手机静置。手柄电量充足，记下 iOS 版本、DualSense 固件和线材。

1. 蓝牙：拔掉线，经 iOS 设置配对 DualSense，打开 NCLR 设置 → PS5 DualSense 手柄 → 检测手柄并测试震动。记录能力提示及是否确实只有手柄震。对比 0%、50%、100%。
2. USB：从 iOS 设置关闭蓝牙，使用能传数据的线直连；确认不是充电但实际仍走蓝牙。重复同一测试，未识别、识别但无能力、能力可用但无效果应分别记录。
3. 两种连接均进世界，打开手柄体感，分别水平转动和抬高手柄，确认相机方向、静止漂移、关闭时无响应、调高灵敏度后幅度增加；测试主副摇杆、Cross、L2、R2。左摇杆为八向 WASD，不是模拟速度。
4. 游戏中确保引擎设置允许手柄和震动，用生存模式玩家实际掉血测试反馈；设置页脉冲不是游戏事件验证。断连或切后台时保持按键，回来后松开并重新按下，检查无卡键，可再次转向和震动。

| 链路 | 能力提示 | 测试脉冲 | 掉血反馈 | 双轴瞄准 | 基础输入 | 断开/恢复 |
|---|---|---|---|---|---|---|
| USB（关闭蓝牙）| 待测 | 待测 | 待测 | 待测 | 待测 | 待测 |
| 蓝牙（拔线）| 待测 | 待测 | 待测 | 待测 | 待测 | 待测 |

系统暴露 `GCController.haptics` 不等于马达已动作；本版用系统手柄触觉引擎的默认输出位置，不模拟 PS5 专用波形或自适应扳机。手柄体感默认关，强度默认 100%，灵敏度默认 1×。
