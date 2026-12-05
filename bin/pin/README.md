# PIN 二次验证版固件（推荐）

设备端强制 6 位 PIN 校验，**所有开锁入口**（Web 后台、Home Assistant/MQTT、UDP 调试）都必须携带正确 PIN。PIN 只存 ESP32 NVS，不写日志/网页/MQTT。

**可配置且跨断电的错误锁定策略**：默认连续错误 5 次锁定 60 秒，连续错误 10 次禁用 3 天；阈值与时长均可在 Web 后台修改。错误计数与到期时间写入 NVS，**断电重启不会清零**。短锁定可用正确 PIN 解除；长期禁用必须等满设定天数，期间正确 PIN 也无法开锁。

**禁用期固件维护开关**：默认允许长期禁用期间通过 Web OTA 升级/替换固件；可在「网络安全」页关闭，关闭后禁用期内 `/update` 返回 403。该开关同样写入 NVS。

**临时访客口令查看也需 PIN**：Web 首页不再自动显示 OTP，须输入开锁 PIN 才显示；`/otp` 接口无 PIN / 错 PIN 返回 403。

> 返回上级查看[版本选择说明](../README.md)。

## 文件清单（SHA256）

| 文件 | 大小 | SHA256 |
|---|---:|---|
| `bootloader.bin` | 20,976 B | `8666916cd4fd69faf82c249374b15c5b4f96513ba4f6558ce211a1982af75077` |
| `partition-table.bin` | 3,072 B | `c7d595c07cf39d98f070c86debb819a239c9e45c291b62a926402e78b4f0659a` |
| `ota_data_initial.bin` | 8,192 B | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `esp32_securitychip.bin` | 1,266,896 B | `f5051b4887ee8ef4bf1bc32d47e0dc1d8652e8d1c65f6b654544269df6cffc82` |

编译来源：GitHub Actions，IDF v5.4。当前版本包含：禁用期 OTA 开关、`nimble_host` 栈溢出修复、`disc_post` 栈溢出修复、OTP 查看 PIN 保护。这是**已实机验证可正常开锁**的版本（密钥须用云端 `askbluetoothkey` 取真 LTMK，见主仓库 README）。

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
4. 同一页面「⏱️ PIN 错误锁定策略」可按需要调整：短锁定次数/秒数、长期禁用次数/天数（填 0 关闭长期禁用），以及「长期禁用期间允许 OTA 升级 / 固件替换」（默认勾选）。保存后写入 NVS，断电仍生效。

### 锁定与恢复规则

| 项目 | 行为 |
|---|---|
| 短锁定 | 默认连续错误 5 次 → 锁定 60 秒（可改 1–50 次 / 10–604800 秒） |
| 长期禁用 | 默认连续错误 10 次 → 禁用 3 天（可改 1–100 次 / 1–365 天，0 关闭） |
| 断电/重启 | **不清除**错误计数和锁定截止时间；到设定时间自动恢复 |
| 解除方式 | 短锁定：正确 PIN 或重设 PIN 立即清零；长期禁用：必须等满天数，正确 PIN 与重设 PIN 均无法绕过 |
| 锁定期间再输错 | 拒绝，但不增加计数、不延长锁定 |
| 时钟未同步时触发 | 时钟就绪后从那一刻起算完整时长，不会因重启被绕过 |
| 禁用期 OTA | 默认允许；取消勾选「长期禁用期间允许 OTA 升级 / 固件替换」后，禁用期内 `/update` 返回 403。重启不受限（NVS 状态不因重启清零），物理串口擦除不受设备端控制 |
| 被禁用后无法升级？ | 登录 Web 后台「网络安全」页把该开关改回允许即可恢复 OTA 能力 |
| 查看状态 | 首页顶部「🔐 PIN 状态」横幅 /「网络安全」页，含剩余时间；MQTT `pin_status` 同样带剩余时间 |

## Home Assistant 接入

HA 原生 Lock 实体已改为**只读状态** `binary_sensor`（点它不再开锁）。开锁需把 [`ha/scripts.yaml`](../../ha/scripts.yaml) 的 `lock_unlock_with_pin` 脚本加入 HA，用脚本卡片调用时弹窗输入 PIN。

- 开锁命令：`UNLOCK:<6位PIN>` 发到 `<mqtt_topic>/set`
- 校验结果：`<mqtt_topic>/pin_status`（`OK` 或拒绝原因）
- 失败提醒自动化：[`ha/automations.yaml`](../../ha/automations.yaml)

详见[主仓库说明书](../../README.md#home-assistant-接入带-pin-二次验证)。

## 私密信息检查

不含真实 MAC / LTMK；仅占位 `04:CD:15:AA:BB:CC` 与 `001122...ccddeeff`。密钥在烧录后经 Web 后台写入 NVS。

## 实测验证

**上一版（PIN 基础版 `f2038465`）**：已实机烧录并端到端验证——连回 `foxwifi`（IP `10.10.50.156`）、Web HTTP 200、裸 `/unlock` 与错误 PIN 返回 403、回读逐字节一致。

**持久化锁定策略版 `8a80a0cb`（上一版，2026-11-30 已烧录）**：回读 SHA256 与本地逐字节一致；重启后 Web HTTP 200，策略页正确显示默认值 5 / 60 / 10 / 3；`POST /config/pin_policy` 保存成功，页面值回显正确；无 PIN 的 `/unlock` 返回 403。

**栈修复 + OTP PIN 版 `f5051b48`（当前版，2026-12-05 已烧录验证）**：
- 门锁 BLE 认证成功（`LOGIN SUCCESS / DEV_OK`），电量 92%、门状态 CLOSED、反锁/童锁 OFF 全部同步 HA。
- 连续两次状态同步 0 栈溢出 / 0 重启（`nimble_host` 4096→8192、`disc_post` 2048→8192 两处修复均生效）。
- `/otp` 无 PIN / 错 PIN 返回 403，正确 PIN 返回 6 位口令；首页不再自动拉取 OTP，新增 PIN 弹窗。
- 密钥用云端 `askbluetoothkey` 取回的真 LTMK（以 `encrypt_type=0` 写入）；本地缓存的 64Hex 是假密钥，排查详情见主仓库 README「踩坑记录」。

**历史版本 `89eccdcc`（禁用期 OTA 开关版）**：回读 SHA256 逐字节一致；策略页复选框默认勾选，四个数值 5/60/10/3；`POST /config/pin_policy` 保存成功；无 PIN `/unlock` 返回 403。未做真实禁用触发（按设计无法提前解除）。
