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
| `bootloader.bin` | 20,976 B | 引导程序 | `f6ce14b8649a32f2f675a65e7512832d338f0889ea4909177946b26871e13585` |
| `partition-table.bin` | 3,072 B | 分区表（2×3MB OTA） | `c7d595c07cf39d98f070c86debb819a239c9e45c291b62a926402e78b4f0659a` |
| `ota_data_initial.bin` | 8,192 B | OTA 分区初始化数据 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `esp32_securitychip.bin` | 1,238,688 B | 主应用程序固件 | `ea05472b13f6aa7c511298c2038443f29b6a7a08e1424e06d9d33360cae57ae3` |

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

### 烧录后

1. 打开串口监控（波特率 115200）确认启动日志，或直接访问 ESP32 的 Web 后台。
2. 首次使用需先配置 Wi-Fi（Web 后台「网络」页），再在「门锁」页填写门锁 MAC 与 LTMK。
3. 若之前刷过其他固件，建议先 `esptool --port COM6 erase_flash` 清空再烧录，避免 NVS 残留配置冲突。

## 重新编译

修改源码后推送到 `main` 分支会自动触发 `.github/workflows/build-firmware.yml`，编译成功后到该 Actions Run 页面下载 `esp32s3-firmware` artifact，替换本目录文件即可。
