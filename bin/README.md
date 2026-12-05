# 预编译固件下载（ESP32-S3 / 16MB Flash）

本目录提供两个版本的固件，由 GitHub Actions（IDF v5.4 Docker 镜像）自动编译，**请选择其一烧录**：

| 版本 | 目录 | 适用场景 | 推荐度 |
|---|---|---|---|
| **PIN 二次验证版**（2026-11-30 新） | [`pin/`](pin/) | 接入 Home Assistant / 多人可访问 HA / 注重安全：所有开锁入口都需 6 位 PIN | ✅ **推荐** |
| **无 PIN 经典版**（2026-11-30 前稳定版） | [`legacy/`](legacy/) | 单人使用、追求一键开锁、不接入 HA、或 PIN 版出问题需回退 | 兼容备选 |

> 两版都是**同一硬件**（ESP32-S3 QFN56 / 16MB Flash / 8MB PSRAM / USB-Serial-JTAG），分区表一致，**可互相直接覆盖烧录**，NVS 配置（Wi-Fi / MQTT / 门锁 MAC / LTMK）不会丢失。

## 两版区别一览

| 对比项 | PIN 二次验证版 `pin/` | 无 PIN 经典版 `legacy/` |
|---|---|---|
| Web 后台开锁 | 弹窗输入 6 位 PIN | 登录后一键开锁 |
| HA / MQTT 开锁 | 必须 `UNLOCK:<PIN>`，设备端校验 | 发 `UNLOCK` 即开 |
| UDP 调试开锁 | 必须 `unlock:<PIN>` | 发 `unlock` 即开 |
| HA 门锁实体 | 只读 `binary_sensor` 状态 + PIN 脚本 | 可一键开锁的 Lock 实体 |
| 临时访客口令查看 | 需输入 PIN 才显示（`/otp` 无 PIN 返回 403） | 打开页面即显示 |
| PIN 连续错误 | 可配置：默认 5 次锁 60 秒 + 10 次禁用 3 天，**断电不清除** | 无此机制 |
| 禁用期 OTA 开关 | 可配置，默认允许；关闭后禁用期内禁止 Web OTA / 固件替换 | 无此机制 |
| 未设置 PIN 时 | **拒绝一切开锁**（先设 PIN 才能开） | 不校验，直接开 |
| 主固件大小 | 1,266,896 B | 1,244,912 B |
| 主固件 SHA256 | `f5051b48...df6cffc82`（OTP PIN + 栈修复版） | `b6d18bed...d036026e` |

> **安全提醒**：经典版 `legacy/` 中，任何能访问 HA 或 MQTT Broker 的人都能直接开锁。若家里有多人使用 HA、或 HA 暴露在公网，请务必使用 PIN 版。

## 通用烧录方法

进入所选版本目录（以 PIN 版为例）：

```bash
cd bin/pin
esptool --port COM6 --baud 460800 write_flash -z \
  0x0 bootloader.bin \
  0x8000 partition-table.bin \
  0xd000 ota_data_initial.bin \
  0x20000 esp32_securitychip.bin
```

每个版本目录内都附有 `flash_command.txt`（同样的命令，改端口即可用）。图形界面烧录工具按同样地址加载 4 个文件。

## 已验证的私密信息检查

两版固件均**不含任何真实门锁 MAC 或 LTMK**，仅含源码占位默认值：

- 占位 MAC：`04:CD:15:AA:BB:CC`
- 占位 LTMK：`001122...ccddeeff`（64 位 Hex 默认值）
- 固定 AES IV：`7aa4c68c590d4031b980d98b41023800`

烧录后请通过 Web 后台（`http://<ESP32_IP>/` → 门锁页）填写你的门锁 MAC 与 LTMK；填写后密钥保存在 ESP32 NVS，不会进入固件。

## 首次配网（两版相同）

未配置 Wi-Fi 时上电会自动开启热点，无需预先知道 IP：

1. 连接热点 **`LockBridge-XXXX`**（密码 `12345678`）。
2. 浏览器打开 **`http://192.168.4.1/`**，填入 2.4GHz Wi-Fi、门锁 MAC、LTMK。
3. 点「保存并重启」，设备自动连家里 Wi-Fi。之后从路由器找到 IP，浏览器访问 `http://<ESP32_IP>/` 进入 Web 后台。

> **PIN 版额外一步**：登录 Web 后台 → **网络安全** 页 → 设置 6 位数字开锁 PIN（不可为 `123456`）。设置前所有开锁入口均被拒绝；设置后 HA 需使用 [`ha/scripts.yaml`](../ha/scripts.yaml) 的 PIN 脚本开锁。详见[主仓库说明书 PIN 章节](../README.md#home-assistant-接入带-pin-二次验证)。

## 版本选择建议

- **推荐 PIN 版**：家里有多人用 HA、HA 有访客账号、或门锁关系财产安全 —— 用 `pin/`。
- **经典版适用**：完全单人、设备不接 HA、只在内网点击开锁、且能接受"知道 IP 就能开" —— 用 `legacy/`。
- **不确定时选 PIN 版**：安全性只增不减，代价是每次开锁多输一次 6 位 PIN。

## 实测验证记录

- **经典版 `legacy/`**（2026-11-30）：端到端验证通过——SoftAP 配网、STA 连 `foxwifi`、Web HTTP 200、25 秒 0 重启 / 0 panic / 0 assert、ping 0% 丢包。
- **PIN 版 `pin/`**（2026-11-30 ~ 12-05）：基础 PIN 版→持久化锁定策略版→栈修复版→OTP PIN 版，逐版实机烧录验证。当前发布的 **OTP PIN 版（`f5051b48`）** 验证结论：
  - 门锁 BLE 认证成功（`LOGIN SUCCESS / DEV_OK`），电量、门状态、反锁/童锁全部同步到 HA。
  - 连续状态同步 0 栈溢出 / 0 重启（`nimble_host` 与 `disc_post` 两处栈溢出均已修复）。
  - `/otp` 无 PIN / 错 PIN 返回 403，正确 PIN 返回 6 位口令；Web 首页不再自动显示口令。
  - 无 PIN 开锁返回 403；密钥用云端 `askbluetoothkey` 取的真 LTMK（`encrypt_type=0`）。详见主仓库 README 的「踩坑记录」。

## 重新编译

推送到 `main` 分支会自动触发 `.github/workflows/build-firmware.yml`；编译产物在 Actions Run 页下载后放入对应版本目录即可。
