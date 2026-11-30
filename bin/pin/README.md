# PIN 二次验证版固件（推荐）

设备端强制 6 位 PIN 校验，**所有开锁入口**（Web 后台、Home Assistant/MQTT、UDP 调试）都必须携带正确 PIN。PIN 只存 ESP32 NVS，不写日志/网页/MQTT；连续 5 次错误锁定 60 秒。

> 返回上级查看[版本选择说明](../README.md)。

## 文件清单（SHA256）

| 文件 | 大小 | SHA256 |
|---|---:|---|
| `bootloader.bin` | 20,976 B | `ee14bc740774b36571d842678ea0238bac7d0fc9564ec5bb155171ace161984c` |
| `partition-table.bin` | 3,072 B | `c7d595c07cf39d98f070c86debb819a239c9e45c291b62a926402e78b4f0659a` |
| `ota_data_initial.bin` | 8,192 B | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `esp32_securitychip.bin` | 1,251,392 B | `f2038465093ad71c17328184b2f04e4752bec9cd3b5e067720125c65b90b3ca9` |

编译来源：GitHub Actions Run `46362412354`，源码 commit `cba5ea8` / 固件 commit `562d1c1`，IDF v5.4。

## 烧录

```bash
cd bin/pin
esptool --port COM6 --baud 460800 write_flash -z \
  0x0 bootloader.bin \
  0x8000 partition-table.bin \
  0xd000 ota_data_initial.bin \
  0x20000 esp32_securitychip.bin
```

图形界面加载：`bootloader.bin`@0x0、`partition-table.bin`@0x8000、`ota_data_initial.bin`@0xd000、`esp32_securitychip.bin`@0x20000。

## 烧录后必须做：设置开锁 PIN

1. 浏览器打开 `http://<ESP32_IP>/` 并登录（默认密码 `admin`，如已改过用你自己的）。
2. 进入 **网络安全** 页 → 「🛡️ 开锁二次验证 PIN」→ 填入 6 位数字（**不可为 `123456`**）→ 保存。
3. **设置前所有开锁入口均被拒绝**，这是刻意设计，避免弱默认 PIN 被利用。

## Home Assistant 接入

HA 原生 Lock 实体已改为**只读状态** `binary_sensor`（点它不再开锁）。开锁需把 [`ha/scripts.yaml`](../../ha/scripts.yaml) 的 `lock_unlock_with_pin` 脚本加入 HA，用脚本卡片调用时弹窗输入 PIN。

- 开锁命令：`UNLOCK:<6位PIN>` 发到 `<mqtt_topic>/set`
- 校验结果：`<mqtt_topic>/pin_status`（`OK` 或拒绝原因）
- 失败提醒自动化：[`ha/automations.yaml`](../../ha/automations.yaml)

详见[主仓库说明书](../../README.md#home-assistant-接入带-pin-二次验证)。

## 私密信息检查

不含真实 MAC / LTMK；仅占位 `04:CD:15:AA:BB:CC` 与 `001122...ccddeeff`。密钥在烧录后经 Web 后台写入 NVS。

## 实测验证（2026-11-30）

- 烧录后自动连回原 Wi-Fi（`foxwifi`，IP `10.10.50.156`），Web HTTP 200。
- 裸 `/unlock`（无 PIN）与错误 PIN `000000` 均返回 HTTP 403「尚未设置开锁 PIN…」。
- 首页显示未设置 PIN 的红色警告。
- 主固件回读 SHA256 与本地逐字节一致。
