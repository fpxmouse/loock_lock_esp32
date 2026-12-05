# ESP32-S3 Xiaomi / Loock BLE SecurityChip 独立开锁与 OTA 网关

> **来源与署名 / Source & Attribution**
>
> 本仓库是原项目的完整克隆备份（保留原始提交历史），用于防止原仓库不可访问后代码丢失。
>
> - **克隆来源（原仓库）**：https://github.com/931122/loock_lock_esp32
> - **原作者**：yxl（GitHub：[@931122](https://github.com/931122)，yinxianglu1993@gmail.com）
> - **原始提交**：`2470b0fc2a251a7d148bd75f193980e609a375e7`（2026-10-06）
> - **克隆日期**：2026-11-27
>
> 原仓库未声明开源许可证，项目版权归原作者所有。本仓库仅作备份保存；如原作者提出要求，将立即移除。

本项目实现了在 ESP32-S3 上独立与米家/鹿客智能门锁（`loock.lock.v16` 等 Miot BLE 安全芯片门锁）完成全套 SecurityChip BLE 双向非对称认证握手并安全执行近场开锁，完全脱离手机米家 App 与云端依赖，支持 Home Assistant MQTT 自动发现接入、Web 紧凑选项卡管理与无线双分区 OTA 升级。

---

## 核心特性

1. **完整 SecurityChip 加密栈 (纯 C / PSA Crypto / NimBLE)**：
   - **ECDH P-256**：动态生成密钥对，并完成通道 64 字节公钥帧分片传输。
   - **HKDF-SHA256**：结合 ECDH 协商秘钥与明文 LTMK 派生 64 字节 Session Key。
   - **CRC32 (Little-Endian)**：计算对端公钥校验和。
   - **AES-128-CCM**：构建 8 字节 Login Token 并通过 Channel 流式上报。
   - **DEV_OK 认证**：门锁返回 `21 00 00 00` 即认证成功。
   - **Operate 解锁**：组装 AES-CCM 加密帧写至 Characteristic `49`，门锁电机物理开锁。

2. **多参数动态可配置 (零硬编码，NVS 持久化)**：
   - **门锁配置**：MAC 地址、加密类型（0明文/1云端密文派生）、临时 PIN 码、LTMK、AES IV。
   - **MQTT / HA 配置**：Broker IP、端口、用户、密码、Topic 前缀、HA 锁实体名称、自动回锁延时（秒），支持热重载。
   - **网络配置**：Wi-Fi SSID 与密码（保存后自动安全重启连接）。

3. **单屏紧凑 Web 管理后台**：
   - 顶部导航栏划分为 5 大选项卡：`🚪 控制` / `🔒 门锁` / `📡 MQTT` / `📶 网络` / `🚀 升级`。
   - 界面高度保持在单屏内（约 400px），无需冗长滚动。
   - 提供状态卡片、一键开锁测试与设备软重启按钮。

4. **Home Assistant MQTT 自动发现 (MQTT Discovery)**：
   - 启动时自动向 `homeassistant/binary_sensor/<dev_id>_lock/config` 发布**只读门锁状态**实体。
   - **开锁不再通过 HA 原生 Lock 实体直接触发**（避免任何进入 HA 的人一键开锁）。必须使用下方 `ha/scripts.yaml` 中带 PIN 的脚本，由设备端校验 6 位 PIN 后才执行。

4.1 **🛡️ 开锁二次验证（设备端 PIN，全入口强制）**：
   - 所有开锁入口（Web 后台、HA/MQTT、UDP 调试命令）都必须在命令中携带同一个 6 位数字 PIN，**由 ESP32 本地校验**。
   - PIN 只在设备 NVS 中保存，永不写入日志、网页源码或 MQTT 主题。默认 PIN `123456` 仅作为占位，**在用户主动修改前所有开锁均被拒绝**。
   - **可配置的错误锁定策略**（Web 后台「网络安全」页修改，写入 NVS）：
     - 短锁定：默认连续错误 **5 次** → 锁定 **60 秒**（范围 1–50 次 / 10–604800 秒）。
     - 长期禁用：默认连续错误 **10 次** → 禁用 **3 天**（阈值 0 可关闭；范围 1–100 次 / 1–365 天）。
     - **错误计数与锁定截止时间都存 NVS，断电重启不会清零**；到设定时间自动恢复。
     - **短锁定**可用正确 PIN（或重新设置 PIN）立即解除并把错误计数清零；**长期禁用必须等到期**，期间连正确 PIN 也被拒绝，且重设 PIN 不能绕过。锁定期间提交错误 PIN 不会增加计数、也不会延长锁定。
     - 若锁定发生时设备时钟尚未同步，会在时钟就绪后从那一刻起算完整时长（失败保险，不会因重启被绕过）。
     - 首页与「网络安全」页实时显示剩余锁定/禁用时间；MQTT `pin_status` 也带剩余时间。
     - **长期禁用期间的固件维护开关**：默认允许 Web OTA 升级/固件替换；可在「网络安全」页关闭。关闭后，长期禁用期间 `/update` 一律返回 403，须先重新允许才能升级。**重启不在拦截范围**（禁用状态存 NVS，重启不会绕过）；物理串口 `esptool` 擦除不受设备端控制。
   - 校验失败原因通过 `<mqtt_topic>/pin_status` 主题发布，可在 HA 中创建提醒自动化。
  - **临时访客口令（OTP）查看同样需 PIN**：Web 后台不再自动显示口令，须点「查看口令」并输入开锁 PIN 才显示；`/otp` 接口无 PIN 或错 PIN 均返回 403。刷新口令在本次页面会话内存中复用已验证 PIN，不写入 localStorage/cookie。

5. **无线双分区 OTA 固件升级**：
   - 16MB Flash 定制分区表：`ota_0` (3MB) 与 `ota_1` (3MB)。
   - 内置 HTTP 服务器（端口 80），支持流式写入、自动校验与无缝热重启。
   - 包含一键刷机脚本 `ota.py`，无需连接 USB 即可通过 Wi-Fi 升级固件。

6. **实时 UDP 远程调试日志**：
   - ESP32 通过 UDP（端口 8888）向局域网广播日志，并动态学习监听客户端 IP，便于脱机调试。

---

## 🔑 门锁 LTMK 密钥获取指南

### 1. 什么是 LTMK？有有效期吗？
- **LTMK (Long Term Master Key，长期主密钥)**：门锁在绑定到米家时与云端协商生成的 32 字节（64 位十六进制）核心硬件绑定密钥。
- **有效期**：**永久有效，没有时间过期概念**。门锁属于纯离线蓝牙设备，只要你不在米家 App 中“解绑/删除门锁”或长按门锁物理 Reset 键恢复出厂设置，该密钥将永久生效。日常断电、更换电池、修改米家密码、Wi-Fi 变更均不会导致其失效。

> ⚠️ **血泪教训（2026-12 实测）**：本地缓存里那串 64 位 Hex **不一定是门锁 LTMK**。`bluetooth_token_sync` / MMKV 里的值可能是米家通用 BLE 凭证，`ble_device_prop_cache.xml` 的 `encryptedToken` 也不是 LTMK。**唯一可靠来源是米家云端 `askbluetoothkey` 接口**（见方式二）。本仓库曾因误用本地缓存值导致门锁持续返回 `DEV_FAIL`，排查数日。请优先用方式二。

### 2. 获取 LTMK 的两种途径（推荐顺序：云端优先）

#### 方式一：从米家云端提取（✅ 强烈推荐，唯一已实测成功）
本仓库提供 `tools/get_ltmk.py`，扫码登录你自己的米家账号后，从云端 `POST /share/askbluetoothkey` 直接取回该门锁的真实 LTMK。**这是最终成功开锁的方式。**

```bash
# 1) 装依赖（仅需一次）
pip install requests qrcode cryptography

# 2) 扫码登录并按 MAC 精确取钥匙（生成二维码图片，手机扫码并在手机上点「确认登录」）
python3 tools/get_ltmk.py --qr -s cn --mac "你的门锁MAC" --pin "你的开门PIN" \
    --qr-file mi_login_qr.png --out ltmk.json

# 3) 脚本会打印 ★ LTMK (hex) ——这就是明文 32 字节密钥
#    把它以 encrypt_type=0 写入 ESP32 Web 后台「门锁」页即可
```

- `--pin` 填你的**开门数字 PIN**（米家 App 里开锁用的那个）。云端返回 `encrypt_type=1` 密文时，脚本用 `MD5(PIN)` + AES-CBC 自动解出明文；`encrypt_type=0` 时直接是明文。
- 脚本内置 `--self-test`（纯离线自检）和 `--diag`（网络自检，不碰账号），可先跑这两个确认环境。
- 首次登录会话缓存到 `~/.mi_ltmk_session.json`（等同云端登录态），下次免扫码；`--clear-cache` 可删除。
- **重要**：`encrypt_type=1` 的 AES-CBC 无填充校验，**PIN 输错也会解出 32 字节但密钥是错的**。唯一判据是 BLE 登录握手成功（设备日志出现 `LOGIN SUCCESS / DEV_OK`）。若开锁被拒，先用 `--clear-cache` 重登并核对 PIN。
- 输出的 `ltmk.json` 含最高权限凭据，用完请删除，切勿提交 git。

> 为什么不用 `blt_get_beaconkey`？那个接口对多数门锁只返回全 `FF` 占位值，不是有效蓝牙密钥。旧版提取工具调错接口是历史上的常见坑。

#### 方式二：从 Android 手机米家 App 本地数据提取（⚠️ 仅供参考，可能不是 LTMK）
在已 Root 的安卓手机或安卓模拟器中，打开米家 App 并进入门锁插件开过一次锁后，数据会缓存在本地。**注意：这里的 64 位 Hex 可能是通用 BLE 凭证而非门锁 LTMK，实测在本项目 `loock.lock.v16` 上就是假值。若用它开锁返回 `DEV_FAIL`，请改用方式一。**

> 版本要求：**必须使用旧版米家 App v11.4.603**（新版米家已不再生成 `bluetooth_token_sync`）。本仓库提供安装包，见下方「旧版米家 App 备份」。

- **MMKV 缓存**：`/data/data/com.xiaomi.smarthome/files/mmkv/bluetooth_token_sync`，搜门锁 MAC，其后的 64 位 Hex 是候选值。格式：`[4B 长度][4B CRC32] + N 条 104B 记录`，每条 `MAC + 分隔符 + MAC + "A@" + 64Hex`；配套 `.crc` 文件首 4 字节小端为数据区 CRC32。
- **SharedPreferences 缓存**：`/data/data/com.xiaomi.smarthome/shared_prefs/ble_device_prop_cache.*.xml`，门锁节点的 `encryptedLtmk`/`pincode`/`encryptedToken` 字段。多数情况为空；`ltmkEncryptType=1` 仅表示需 PIN 解密，但缺密文时无法解。

#### 旧版米家 App 备份（v11.4.603）
- **下载**：[GitHub Release 页面](https://github.com/fpxmouse/loock_lock_esp32/releases/tag/apps-mihome-11.4.603) ｜ [APK 直链](https://github.com/fpxmouse/loock_lock_esp32/releases/download/apps-mihome-11.4.603/com.xiaomi.smarthome_11.4.603-11041603_minAPI24.arm64-v8a._apkmirror.apk)
- **包名**：`com.xiaomi.smarthome`，版本 `11.4.603` (11041603)，`arm64-v8a`，最低 Android 7.0 (API 24)
- **SHA256**：`8d5f694162db6a278dd45533663e138669e613561de742a9ae6e1c20c99d399f`
- **来源**：[APKMirror 原始下载页](https://www.apkmirror.com/apk/beijing-xiaomi-mobile-software-co-ltd/mihome/xiaomi-home-11-4-603-release/)
- **为何用 Release 而非仓库目录**：APK 为 212 MB，超过 GitHub 普通仓库单文件 100 MiB 的硬性限制，故以 Release Asset 分发，保持仓库本体轻量。
- 因文件较大（212 MB）未纳入 Git 仓库；本仓库仅保存下载引用与校验值，便于后续复现。

#### 方式二：使用云端工具提取（开源工具）
使用开源 Python 工具 [Xiaomi Cloud Tokens Extractor](https://github.com/PiotrMachowski/Xiaomi-cloud-tokens-extractor)：
```bash
python3 token_extractor.py
```
- 输入小米账号和密码登录后，找到门锁条目。
- 注意：门锁在基础设备列表中通常显示 12 字节的通用 `TOKEN`；若工具支持拉取 BLE BeaconKey/SecureKey 接口（`https://api.io.mi.com/app/v2/device/blt_get_beaconkey`，入参为门锁的 `did`），则返回的 `key` 字段即为 64 位 Hex。

### 3. 云端密文与明文派生关系
从云端或本地抓取到的 64 位 Hex 通常根据 `encrypt_type` 分为两种形态：
- **加密类型 0（明文 LTMK）**：直接为真实 32 字节通信密钥。
- **加密类型 1（云端加密 LTMK）**：由你的开门数字 PIN 码加密：
  - 算法：`AES-128-CBC`（无填充，NoPadding）
  - 密钥：`MD5(开门PIN码)`（例如 `MD5("123456")` -> 16 字节）
  - 固定 IV：`7aa4c68c590d4031b980d98b41023800`

> 🛡️ **安全保证**：在 ESP32 Web 后台（`http://<ESP32_IP>/`）的“门锁”选项卡中，选择类型 1 并输入 PIN 码与云端密文后，ESP32 仅在内存中临时计算出明文 LTMK 保存至 Flash，**PIN 码会被立即擦除清零，绝不存入 Flash**。

### 4. 踩坑记录（2026-12 实机排障总结）

按键门锁 `loock.lock.v16`（Lockin Smart Lock SV40，`MAC 已脱敏`）从"PIN 版固件从未能开锁"到成功，逐层排除了以下问题。这些坑对同型号锁有参考价值：

| # | 现象 | 根因 | 解决 |
|---|---|---|---|
| 1 | 每次同步状态就崩溃重启，日志 `A stack overflow in task nimble_host` | ECDH/HKDF 计算时 `nimble_host` 任务栈仅 4096 字节溢出 | `sdkconfig.defaults` 提高 `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE=8192` |
| 2 | 状态读完后仍崩溃重启，日志 `A stack overflow in task disc_post` | 关闭 BLE 后 `disconnect_post_op_task` 里 `ensure_ecdh_key_ready()` 预生成密钥栈不足（2048 字节） | `miot_ble.c` 把 `disc_post` 任务栈提高到 8192 |
| 3 | 认证稳定返回 `DEV_FAIL`（`22 00 00 00`），换 PIN/换加密类型都无效 | **写入的 LTMK 是假密钥**：本地 `bluetooth_token_sync` 的 64Hex 是米家通用 BLE 凭证，不是门锁 LTMK | 改用 `tools/get_ltmk.py` 从云端 `askbluetoothkey` 取真 LTMK，以 `encrypt_type=0` 写入 → 立即 `LOGIN SUCCESS / DEV_OK` |
| 4 | 一度怀疑米家网关抢占门锁 BLE | 实测删除网关门锁后 ESP32 仍能 `GAP CONNECT status=0` 连上门锁，假设被推翻 | 排除 BLE 占用，聚焦认证令牌本身 |

**关键结论**：固件的 SecurityChip 加密实现（CRC32 / ECDH / HKDF / AES-CCM）与开源原作者版本逐字节一致，用本地真实握手数据离线复现也完全吻合。**问题从来不在代码，而在喂给它的密钥来源。** 排查时请先用方式一确认密钥，再看日志按上表对号入座。

---

## 局域网 HTTP 接口

| 路径 | 方法 | 功能描述 | 示例 / 说明 |
|---|---|---|---|
| `/` | `GET` | 选项卡式 Web 管理与 OTA 上传界面 | 浏览器直接打开 `http://<ESP32_IP>/` |
| `/unlock` | `POST` | 触发开锁，**必须带 6 位 PIN**（JSON `{"pin":"123456"}`） | `curl -X POST http://<ESP32_IP>/unlock -H 'Content-Type: application/json' -d '{"pin":"<你的PIN>"}'` |
| `/otp` | `GET` / `POST` | 生成临时访客口令，**必须带 6 位 PIN**（POST JSON `{"pin":"..."}` 或 query `?pin=`）。 Web 后台不再自动显示口令，须点「查看口令」并输入 PIN | `curl -X POST http://<ESP32_IP>/otp -H 'Content-Type: application/json' -d '{"pin":"<你的PIN>"}'` |
| `/config/pin` | `POST` | 设置 6 位开锁 PIN（不可为 123456），同时清零错误计数与锁定 | JSON `{"pin":"583920"}` |
| `/config/pin_policy` | `POST` | 配置错误锁定阈值、时长与禁用期 OTA 开关（持久化） | JSON `{"lock_fail_n":5,"lock_sec":60,"ban_fail_n":10,"ban_days":3,"ban_allow_ota":1}`（`ban_allow_ota` 省略时按 `1` 处理） |
| `/reboot` | `POST` | 重启 ESP32 设备 | `curl -X POST http://<ESP32_IP>/reboot` |
| `/config/lock` | `POST` | 配置门锁 MAC、加密类型、PIN 与 LTMK | JSON 提交，PIN 仅在内存派生后销毁 |
| `/config/mqtt` | `POST` | 配置 MQTT Broker、端口、主题、名称等 | 热重载，即时重新连接 Broker |
| `/config/wifi` | `POST` | 配置 Wi-Fi SSID 与密码 | 保存后设备自动重启连接新网络 |
| `/status` | `GET` | 获取当前设备系统与运行状态 JSON | `curl http://<ESP32_IP>/status` |
| `/update` | `POST` | 无线 OTA 刷入固件二进制流；若长期禁用且已关闭 OTA 开关，返回 403 | `python3 ota.py <ESP32_IP>` |

---

## Home Assistant 接入（带 PIN 二次验证）

> 现状：任何进入 HA 的人（或任何能连到 MQTT Broker、知道 topic 的人）都不应能一键开锁。
> 本固件把 PIN 校验放在**设备端**，HA 里只放一个"输入 PIN → 发命令"的脚本；即使有人绕过 HA 直接发 MQTT，没有正确 PIN 也开不了锁。

### 第一步：设置开锁 PIN（必做）

1. 浏览器打开 `http://<ESP32_IP>/`，登录后进入 **网络安全** 选项卡。
2. 在「🛡️ 开锁二次验证 PIN」中填写一个 6 位数字（**不要用 123456**），点击「设置开锁 PIN」。
3. 设置完成前，所有开锁入口均被拒绝；Web 首页会显示红色提示。

### 第二步：把脚本加入 Home Assistant

1. 将 [`ha/scripts.yaml`](ha/scripts.yaml) 中的 `lock_unlock_with_pin` 脚本加入 HA：
   - 方式 A：把整个文件复制到 HA 配置目录的 `scripts.yaml`（若你使用拆分配置）。
   - 方式 B：`设置 → 自动化与场景 → 脚本 → 添加脚本`，切到 YAML 模式粘贴脚本定义。
2. 若你改过 MQTT Topic（默认 `lockbridge/loock`），把脚本里的 `topic: lockbridge/loock/set` 改成 `<你的topic>/set`。
3. 在 HA 里创建一个**脚本实体卡片**指向 `script.lock_unlock_with_pin`。点按后会弹出输入框要求输入 6 位 PIN——这就是二次验证。
4. （可选）将 [`ha/automations.yaml`](ha/automations.yaml) 的失败提醒自动化加入 HA，PIN 错误时手机会收到通知。

### 第三步：MQTT 主题变更

| 主题 | 方向 | 说明 |
|---|---|---|
| `<topic>/set` | HA → 设备 | 开锁命令：`UNLOCK:<6位PIN>`；其他命令 `LOCK` / `ON` / `OFF` 不变 |
| `<topic>/state` | 设备 → HA | 门锁状态 `LOCKED` / `UNLOCKED`（只读） |
| `<topic>/pin_status` | 设备 → HA | PIN 校验结果；失败时发布具体原因 |

> **注意**：原来的 `homeassistant/lock/.../config` 实体已改为 `binary_sensor`（只读）。
> 升级固件后 HA 里旧的 Lock 实体会变成"不可用"，删除它即可；新实体为「鹿客门锁 状态」。

### 第四步：把门锁控制界面加到概览（可选）

把 [`ha/dashboard_card.yaml`](ha/dashboard_card.yaml) 整段粘贴到「概览 → 编辑 → 添加卡片 → YAML 模式」，即可在首页得到一个门锁控制面板。

**先创建一个 PIN 输入框 helper**（脚本从这里读取 PIN）：

- 设置 → 设备与服务 → 辅助元素 → 添加 → 文本 / Text
- 名称填「门锁开锁PIN」（生成 `input_text.men_suo_kai_suo_pin`）
- 模式选 **密码（Password）**，最小长度 0、最大长度 6，正则填 `^[0-9]{0,6}$`

面板功能：

- **状态区**：门状态、门锁状态、电池电量、电子反锁、门内童锁，一目了然。
- **🔐 输入 6 位开锁 PIN**：在上方的密码输入框里输入 PIN。
- **🔓 开锁**：点按后脚本读取输入框里的 PIN，发 `UNLOCK:<PIN>` 给 ESP32 校验，正确才开锁；执行后输入框自动清空。
- **🔄 同步状态**：点按后让 ESP32 重新读门锁并刷新 HA 状态（对应 `script.lock_refresh_status`）。

> 为什么不是点按钮弹 PIN 对话框？因为 HA 从仪表盘卡片调用 script 时**不会**弹出脚本的字段输入框（在开发者工具里调用才会）。所以改为在卡片上放一个密码输入框，脚本再读取它。开锁 PIN 始终由 ESP32 本地校验，HA 侧不做判断。

> **状态不是实时推送**：固件只在 BLE 操作(开锁/上锁/同步)后读一次门锁状态并上报，没有定时轮询。别人用钥匙开门、门被物理关上，HA 不会自动知道——需要点「🔄 同步状态」，或用自动化定时调用 `script.lock_refresh_status`（建议 1~5 分钟一次，太频繁会增加 BLE 连接和门锁耗电）。

该卡片只依赖上面两个脚本、一个 input_text helper 和 MQTT Discovery 生成的实体，不改设备固件。若改过实体名或 MQTT Topic，按实际情况替换 YAML 里的 `entity` / `service`。

### 常见问题

- **点 HA 里的旧锁实体没反应？** 正常，已禁用直接开锁。请用带 PIN 的脚本。
- **点开锁按钮后提示"缺少开锁 PIN"？** 说明 PIN 输入框是空的。先在卡片的「🔐 输入 6 位开锁 PIN」里输入 PIN，再点开锁。
- **概览提示"配置错误"？** 检查是否用了旧版卡片 YAML（`type: buttons` / `call-service`）。请改用当前版本：`horizontal-stack` + `button` + `perform-action`。
- **状态显示"正在开锁"后一直是 LOCKED？** 实际门锁可能已开但状态未刷新。点「🔄 同步状态」重新读取。
- **忘记 PIN？** 无法从设备读回（PIN 只存 NVS 且日志绝不输出）。可通过串口进入配网模式重新配置，或直接擦除 NVS 后重新走配网流程（会清空 Wi-Fi / MQTT 设置）。
- **PIN 输错太多次会怎样？** 达到短锁定阈值（默认 5 次）锁定 60 秒；达到长期禁用阈值（默认 10 次）禁用 3 天。期间所有开锁入口均拒绝，且**重启/断电不会解除**——只有正确 PIN 或时间到期才恢复。
- **短锁定被锁了但不想等？** 输入正确 PIN（或重设 PIN）即可立即清零。
- **长期禁用能提前解除吗？** 不能，必须等满设定天数；期间正确 PIN 也被拒绝，重设 PIN 同样无法绕过。这是刻意设计，避免误操作后立刻又开门。
- **能自己改阈值和时长吗？** 能。「网络安全」页 →「⏱️ PIN 错误锁定策略」，四项数值均可改；长期禁用阈值填 `0` 可关闭长期禁用。
- **长期禁用期间还能 OTA 升级吗？** 默认可以。若不希望被刷机绕过，在同一页取消勾选「长期禁用期间允许 OTA 升级 / 固件替换」并保存；此后禁用期内 `/update` 返回 403。被锁住时仍可登录 Web 后台把该开关改回允许来自救。物理串口 `esptool` 擦除设备端无法阻止，需靠物理接触控制。

---

## 预编译固件（免编译，直接烧录）

不想安装 ESP-IDF 工具链？仓库 [`bin/`](bin/README.md) 目录提供由 GitHub Actions（IDF v5.4）自动编译的固件，**两个版本任选其一**：

| 版本 | 目录 | 说明 | 推荐 |
|---|---|---|---|
| **PIN 二次验证版** | [`bin/pin/`](bin/pin/README.md) | 所有开锁入口需 6 位 PIN，HA 只读状态 + PIN 脚本 | ✅ **推荐** |
| **无 PIN 经典版** | [`bin/legacy/`](bin/legacy/README.md) | 一键开锁，适合单人/不接 HA/回退 | 兼容备选 |

- 适用：**ESP32-S3 / 16MB Flash / 8MB PSRAM**（USB-Serial/JTAG 口）；两版分区表一致，可直接互相覆盖，NVS 配置不丢。
- 每版内含：`bootloader.bin`、`partition-table.bin`、`ota_data_initial.bin`、`esp32_securitychip.bin` 及 `flash_command.txt`。
- 已检查：**两版均不含任何真实门锁 MAC / LTMK**，仅含源码占位默认值；密钥在烧录后自行通过 Web 后台填写。
- **首次配网**：固件内置 SoftAP 强制门户——未配置 Wi-Fi 时上电自动开热点 `LockBridge-XXXX`（密码 `12345678`），浏览器打开 `http://192.168.4.1/` 即可一次配置 Wi-Fi + 门锁 MAC + LTMK，重启后自动连家里网。
- **PIN 版额外一步**：登录 Web 后台 → 网络安全页设置 6 位 PIN（设置前拒绝一切开锁）。
- 完整版本对比、SHA256、烧录命令、选择建议见 [`bin/README.md`](bin/README.md)。

---

## 命令行 OTA 升级使用方式

代码编译与升级完全支持无线操作：
```bash
# 1. 编译生成二进制固件
cd esp32_securitychip
idf.py build

# 2. 通过 Wi-Fi 推送升级到 ESP32
python3 ota.py [ESP32_IP]
```
ESP32 将在约 15 秒内流式写入备用分区、校验并自动重启生效。

