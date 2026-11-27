# 小爱音箱对讲机（移动端安装包备份）

> 本页标题按使用用途命名。安装包内部标识为「智能中控 / HomeGui」（Bundle ID `com.homegui.app`，版本 `0.1.0`）。以下内容基于对 APK / IPA 的静态提取，未在真机运行验证；功能判断以包内配置与依赖库为依据。

## 文件清单

| 文件 | 目标平台 | 大小 | MD5 |
|---|---|---:|---|
| `home_gui.apk` | Android | 52 MB | `15de50496326be59b7617f1dc5a63b7b` |
| `home_gui.ipa` | iOS | 29 MB | `527a275b3f7dd8fdf96d351b45d82f8e` |

## 包内标识

| 项目 | Android 包 | iOS 包 |
|---|---|---|
| 应用名 | —（内部工程名 `home_gui`） | 显示名「智能中控」，Bundle Name `HomeGui` |
| 版本 | Gradle 插件 7.4.2 构建 | `0.1.0`（`CFBundleVersion` 与 `CFBundleShortVersionString` 一致） |
| 最低系统 | 含 `armeabi-v7a` 库，推测兼容 32/64 位 Android | iOS 15.0，仅 `arm64` |
| 设备 | `arm64-v8a` / `armeabi-v7a` / `x86` / `x86_64` | iPhone 与 iPad，支持横屏与竖屏 |
| 技术栈 | Qt 6 + QML，Agora RTC SDK | 同名 Qt 应用，内嵌 Agora RTC / 音频处理 framework |

## 从包内配置观察到的功能

1. **局域网视频监控**：内置 ONVIF 与 RTSP 摄像头配置，使用 libav 解码、QML 视频渲染；预置「前门摄像头」「客厅」两路。
2. **Home Assistant 控制**：内置 HA 服务地址与鉴权配置；动作列表涵盖全屋总控、电饭煲、智能蒸煮、滚筒洗衣机、客厅灯、餐厅灯、洗漱台、走廊灯、北卧室灯、床头灯、主卧插座、餐桌插座等实体；另有城市天气（中国天气接口，`enabled: true`）。
3. **语音与对讲**：链接 Agora RTC SDK（实时音频／网络电话能力）；iOS 权限声明为「用于智能语音控制、语音对讲及网络电话」。另有小智 AI 语音客户端配置（`xiaozhi`，`enabled: false`，默认关闭）。
4. **屏幕电源管理**：定时黑屏时段、空闲超时、临时唤醒时长等配置项（原配置面向 `RK3568` / 800×480 屏幕的嵌入式中控场景）。
5. **网络与权限**：Android 清单包含麦克风/相机/本地网络相关权限；iOS 声明了麦克风、相机、本地网络用途，使用 Bonjour 服务 `_http._tcp`、`_hap._tcp`，开启后台音频，并允许本地网络明文 HTTP。

## 安装说明

- **Android**：下载 `home_gui.apk` 后，在系统中允许「安装未知来源应用」再安装。包内同时含 64 位与 32 位库，Arm64 设备优先。
- **iOS**：`home_gui.ipa` 内未见 `embedded.mobileprovision` 与 `_CodeSignature` 目录，属于未签名包。需使用有效开发者证书重新签名后进行侧载，或通过 TestFlight / 企业分发渠道安装；直接安装通常会被系统拒绝。

## 安全提示（重要）

`home_gui.apk` 的 `assets/config.yaml` 内含**明文凭据**，包括 Home Assistant 长期访问令牌、摄像头账号密码、内网地址与设备实体 ID。本仓库为公开仓库，安装包一旦推送，任何人都可提取这些信息。本说明文档未复制任何凭据值。

建议：尽快轮换对应的 HA 令牌与摄像头密码；如需要保留原凭据，应将本仓库改为私有仓库，或改用不含凭据的配置重新打包。Git 历史中的敏感数据不能通过删除文件彻底清除。

## 归属与范围

- 安装包由用户于 2026-11-27 提供，原样备份，未做修改。
- 本目录与本仓库主项目（ESP32-S3 门锁 / BLE SecurityChip 网关）**没有代码关联**，仅作为二进制文件托管。
