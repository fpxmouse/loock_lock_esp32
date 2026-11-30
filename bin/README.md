# 预编译固件（ESP32-S3 / 16MB Flash）

本目录存放由 GitHub Actions 自动编译的 ESP32-S3 固件，来源为仓库 `.github/workflows/build-firmware.yml`（IDF v5.4 Docker 镜像，编译时间见下方记录）。普通人无需安装 ESP-IDF，直接用 esptool 烧录即可。

## 已验证的私密信息检查

固件内**不含任何真实门锁 MAC 或 LTMK**。仅含源码原有的占位默认值：

- 占位 MAC：`04:CD:15:AA:BB:CC`
- 占位 LTMK：`001122...ccddeeff`（64 位 Hex 默认值）
- 固定 AES IV：`7aa4c68c590d4031b980d98b41023800`

烧录后请通过 ESP32 的 Web 后台（`http://<ESP32_IP>/` → 门锁页）自行填写你的门锁 MAC 与 64 位 LTMK；填写后密钥保存在 ESP32 的 NVS 中，不会进入本固件。

## 文件清单

| 文件 | 大小 | 说明 | SHA256 |
|---|---:|---|---|
| `bootloader.bin` | 20,976 B | 引导程序 | `ee14bc740774b36571d842678ea0238bac7d0fc9564ec5bb155171ace161984c` |
| `partition-table.bin` | 3,072 B | 分区表（2×3MB OTA） | `c7d595c07cf39d98f070c86debb819a239c9e45c291b62a926402e78b4f0659a` |
| `ota_data_initial.bin` | 8,192 B | OTA 分区初始化数据 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `esp32_securitychip.bin` | 1,251,392 B | 主应用程序固件（含 SoftAP 配网 + 栈溢出/日志锁修复 + **全入口 PIN 二次验证**） | `f2038465093ad71c17328184b2f04e4752bec9cd3b5e067720125c65b90b3ca9` |

> **2026-11-30 更新（PIN 版）**：新增设备端 6 位 PIN 二次验证，覆盖 Web `/unlock`、HA/MQTT `UNLOCK:<PIN>`、UDP 调试 `unlock:<PIN>` 全部入口。HA 原生 Lock 实体改为只读 `binary_sensor`，开锁改用 `ha/scripts.yaml` 的 PIN 脚本。固件字节级检查：无真实 MAC、无真实 LTMK，仅含默认 PIN 占位 `123456`（未修改前拒绝一切开锁）。

目标芯片：**ESP32-S3（QFN56，8MB 内置 PSRAM，16MB Flash，USB-Serial/JTAG）**，与项目 `sdkconfig.defaults` 配置一致。

## 烧录方法

### 方式一：esptool 命令行（推荐）

匹配本机 COM 口（下面以 COM6 为例，Windows 设备管理器中查看实际端口）：

```bash
cd bin
esptool --port COM6 --baud 460800 write_flash -z \
  0x0 bootloader.bin \
  0x8000 partition-table.bin \
  0xd000 ota_data_initial.bin \
  0x20000 esp32_securitychip.bin
```

同一目录下的 `flash_command.txt` 也保存了这条命令，可直接复制修改端口后执行。

### 方式二：Espressif Flash Download Tool（图形界面）

加载 `bin/bootloader.bin`(0x0)、`partition-table.bin`(0x8000)、`ota_data_initial.bin`(0xd000)、`esp32_securitychip.bin`(0x20000)。

### 烧录后：首次配网（SoftAP 强制门户）

本固件带**首次配网热点**。芯片未配置 Wi-Fi 时，上电会自动开启热点，无需预先知道 IP：

1. 用手机/电脑连接 Wi-Fi 热点 **`LockBridge-XXXX`**（XXXX 为芯片 MAC 末两位），密码 **`12345678`**。
   - 手机通常会自动弹出配网页；若未弹出，手动浏览器打开 **`http://192.168.4.1/`**。
2. 在配网页填入：
   - **Wi-Fi 名称 / 密码**：你家 **2.4GHz** 网络（ESP32 不支持 5GHz）；
   - **门锁 MAC**：`XX:XX:XX:XX:XX:XX` 格式（可留空，稍后再填）；
   - **门锁 LTMK**：64 位 Hex（可留空，稍后到后台填）。
3. 点「保存并重启」。设备重启后自动连接家里 Wi-Fi，回到正常 STA 模式。

连接成功后，从路由器管理页找到 ESP32 的 IP，浏览器访问 `http://<ESP32_IP>/` 进入完整 Web 后台（默认登录密码 `admin`），可随时修改 Wi-Fi、门锁、MQTT 配置或 OTA 升级。

> 说明：配网信息保存在 ESP32 的 NVS 中，不在本固件二进制内。若之前刷过其他固件，建议先 `esptool --port COM6 erase_flash` 清空再烧录，避免 NVS 残留冲突。

## 实测验证记录（2026-11-30）

本固件已在本机 ESP32-S3（COM6）上端到端验证通过：

- **配网热点**：上电后正常广播 `LockBridge-3494`（密码 `12345678`），DNS 强制门户 + 配网页 `http://192.168.4.1/` 均正常。
- **稳定性**：修复了初版 DNS task 栈溢出导致的反复重启（缓冲区移至静态存储 + 栈 6KB），连续观察 20 秒 0 次重启/panic。
- **配网闭环**：手机连接热点并在配网页提交 Wi-Fi 后，配置写入 NVS，设备自动重启切回 STA 模式，成功连接 `foxwifi` 并拿到 IP `10.10.50.156`，Web 后台（端口 80）正常启动，配网热点随之关闭。
- **STA 模式两处崩溃修复（曾导致连上 Wi-Fi 后反复重启、Web 后台打不开）**：
  1. `sys_evt` 栈溢出：`IP_EVENT_STA_GOT_IP` 回调在系统事件小栈里直接跑 `httpd_start()`/MQTT 初始化 → 改为独立 8KB `net_init` 任务执行。
  2. 日志锁嵌套：`net_log` 的 vprintf hook 内部 `sendto()`（lwIP 会再打日志）在 IDF 5.4.5 下重入 esp_log 自旋锁，触发 `spinlock_acquire assert (lock->count==0)` → 禁用远程日志 hook（UDP 开锁命令监听仍保留）。
  3. 最终验证：连续观察 25 秒 0 重启 / 0 panic / 0 assert，Web 服务器完整启动，`http://10.10.50.156/` 返回 HTTP 200（登录页），ping 0% 丢包。
- **注意**：配网页需连接到 **2.4GHz** Wi-Fi；若刷入后 Web 打不开，先看串口日志是否反复 `Rebooting`（多为崩溃重启，而非网络问题）。

## 重新编译

修改源码后推送到 `main` 分支会自动触发 `.github/workflows/build-firmware.yml`，编译成功后到该 Actions Run 页面下载 `esp32s3-firmware` artifact，替换本目录文件即可。
