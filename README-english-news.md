# 国际英文新闻 IPTV 源（2026-10-04 实测）

配套文件：`english-news.m3u`

## 结果总览

| 分类 | 条数 |
|---|---|
| ✅ **直连可用**（可直接进 Fred TV） | **25 条** |
| 🟡 需代理（Flatpak 里播不了） | 8 条 |
| ❌ 死链 | 5 条 |

筛选来源：iptv-org 国家列表（US / UK / CA / AU / IE / NZ / IN / SG / HK / ZA，共 2956 条）→ 按新闻品牌正则筛出 80 条 → 按名称去重取最高清晰度 38 条 → 逐条深度验证。

**验证方法**：不只测 HTTP 状态，而是**递归解析多级 HLS 清单（master → variant）→ 取末尾 2 个分片 → 单分片 > 5KB 即算可用**。

---

## ✅ 直连可用（25 条）

### 🇺🇸 美国（7 条）
| 频道 | 说明 |
|---|---|
| **Fox News Channel** | 福克斯新闻主频道。注意：**两级 HLS 嵌套**（`index.m3u8` → `tracks-v1a1/mono.m3u8` → TS 分片），部分播放器首帧要等较久 |
| **Fox News Radio** | 福克斯新闻电台版（其实就是音频+画面） |
| **NBC News NOW** | NBC 官方免费 FAST 频道。**MSNBC 的替代品** |
| **Newsmax TV / Newsmax 2** | 美国保守派新闻，Newsmax 2 分片 3.1 MB |
| **Newsmax Spanish** | 西语版，分片高达 8 MB |
| **CNBC**（美国版） | 商业财经 |

### 🇬🇧 英国（2 条）
| 频道 | 说明 |
|---|---|
| **GB News HD** | 英国新闻台，**2160p 真 4K** |
| **Sky News Weather** | 天空新闻气象频道，分片 5.7 MB |

### 🇮🇳 印度（13 条，英语新闻产能最大的地区）
| 频道 | 说明 |
|---|---|
| **NDTV Profit** | 财经，分片 4.1 MB |
| NDTV Rajasthan / NDTV Marathi / NDTV MP-CG | NDTV 区域台 |
| **WION** | 印度国际新闻台 |
| **Republic TV** / Republic Kannada | 共和电视台 |
| **CNBC TV18 / TV18 Prime HD** | CNBC 印度财经 |
| CNBC Awaaz（印地语）/ CNBC Bajar（古吉拉特语） | CNBC 地方语种财经 |
| **Zee Business** | 印度财经 |

### 🇦🇺 澳洲（3 条）
- **Sky News Extra 1 / 2 / 3**（澳洲天空新闻，1080p）

### 🇿🇦 南非（1 条）
- **SABC News**（南非广播公司新闻台）

---

## 🟡 需代理（8 条）

| 频道 | 地区 |
|---|---|
| NDTV 24x7 / NDTV Good Times | 印度 |
| WION (Adaptive) / India Today | 印度 |
| GB News（1080p 版） | 英国 |
| **CNBC UK** | 英国 |
| **TalkTV** | 英国 |
| KPVM Newsmax 2 | 美国 |

⚠️ **Flatpak 里的 Fred TV 播不了这些**——沙箱拿不到宿主代理。要在宿主 mpv/VLC 里配代理。

```bash
mpv --http-proxy=http://<proxy-host>:<port> "<url>"
```

---

## ❌ 5 条死链（供参考）

- `NDTV India`（HTTP 000）
- `Republic Bangla`、`Republic Bharat`（变体 504）
- `CNBC Asia`（HTTP 000）
- `Fox Business Network`（HTTP 404）

---

## 值得注意的发现

1. **Fox News、Newsmax、GB News、TalkTV 都能拿到公开流**——这几个在中文圈常被认为"没有源"，实际 iptv-org 里有 FAST 平台转播。
2. **BBC 全系在 iptv-org 里都是娱乐/地方台**（BBC Earth、BBC Lifestyle、BBC One/Two…），**没有 BBC News 的公开流**——BBC News 只有 iHeart/付费渠道。
3. **CNN 也没有公开流**（`CNN Prima News` 是捷克台，不是 CNN）。
4. 印度英语新闻源极其丰富（50 条候选），NDTV 和 Republic 系最全。
5. 标注 `[Geo-blocked]` 的多条**实测本机可拉流**（如 Fox News、CNBC 美国版、SABC News）——地区限制标记对某些网络环境不适用。

---

## 验证踩坑记录（重要）

本轮第一遍验证结果是 **0/38 可用**，全是假阴性。原因有两个，都值得记下来：

1. **超时太短**：HLS 多级跳转（master → variant → segment）需要 3 次请求，`--max-time 12` 不够，改成 15 秒后通过。NBC News NOW 单独手测时末分片 874 KB 完全正常。
2. **函数签名错位**：`get(url, px, t=15, ua=None)` 我按 `get(url, px, ua)` 传参，把 UA 当成超时值，导致全挂。

**教训**：验证结果为"全 0"时，先怀疑脚本/超时，别急着相信源都是坏的。

3. **两级 HLS 嵌套要跟到底**：Fox News 的链接是 `index.m3u8` → `tracks-v1a1/mono.m3u8` → `.ts`，只跟一级会拿到 304B 的二级清单而误判。同理，用 `mpv --frames=2` 抽查这类源时**超时给足 30 秒**，否则会假阴性（我抽查时就这么误报过 Fox News，实际分片 181KB 正常）。
