# 无 PIN 经典版固件（兼容备选）

2026-11-30 之前的稳定版（commit `a49101a`）。开锁不做二次验证：HA/MQTT 发 `UNLOCK`、Web 后台登录一键开、UDP 发 `unlock` 即开。

> ⚠️ **安全提醒**：任何能访问 HA 或 MQTT Broker 的人都能直接开锁。若多人用 HA 或 HA 暴露公网，请改用 [PIN 二次验证版](../pin/)。
>
> 返回上级查看[版本选择说明](../README.md)。

## 适用场景

- 完全单人使用，设备不接入 HA。
- 只在可信内网操作，追求一键开锁的便利。
- PIN 版出问题需要临时回退（两版 NVS 配置通用，可直接覆盖烧录）。

## 文件清单（SHA256）

| 文件 | 大小 | SHA256 |
|---|---:|---|
| `bootloader.bin` | 20,976 B | `04c05f0fd4929e7495b1eee304978ed4a738cf0bf020646eef4b8456856e2878` |
| `partition-table.bin` | 3,072 B | `c7d595c07cf39d98f070c86debb819a239c9e45c291b62a926402e78b4f0659a` |
| `ota_data_initial.bin` | 8,192 B | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `esp32_securitychip.bin` | 1,244,912 B | `b6d18bede5b5bbcb1ce95d6f9a8296f8cb57c8625168e2ef50c287b3d036026e` |

编译来源：源码 commit `a49101a`（含 SoftAP 配网 + sys_evt 栈溢出 / 日志锁嵌套崩溃修复），IDF v5.4。

## 烧录

```bash
cd bin/legacy
esptool --port COM6 --baud 460800 write_flash -z \
  0x0 bootloader.bin \
  0x8000 partition-table.bin \
  0xd000 ota_data_initial.bin \
  0x20000 esp32_securitychip.bin
```

图形界面加载：`bootloader.bin`@0x0、`partition-table.bin`@0x8000、`ota_data_initial.bin`@0xd000、`esp32_securitychip.bin`@0x20000。

## 使用要点

- 首次配网：连热点 `LockBridge-XXXX`（密码 `12345678`），打开 `http://192.168.4.1/` 配置 Wi-Fi / 门锁 MAC / LTMK。
- Web 后台：`http://<ESP32_IP>/`（默认密码 `admin`，建议登录后修改）。点「执行一键开锁」即可。
- HA 接入：标准 MQTT Discovery，自动生成可一键开锁的 Lock 实体，命令 `UNLOCK` 发到 `<topic>/set`。
- **无需设置 PIN**（本版无此机制）。

## 私密信息检查

不含真实 MAC / LTMK；仅占位 `04:CD:15:AA:BB:CC` 与 `001122...ccddeeff`。

## 实测验证（2026-11-30）

SoftAP 配网正常；STA 连 `foxwifi` 拿到 IP `10.10.50.156`；Web HTTP 200；连续 25 秒 0 重启 / 0 panic / 0 assert；ping 0% 丢包。
