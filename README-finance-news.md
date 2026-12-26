# 国际财经/新闻 IPTV 源（2026-10-04 实测）

配套文件：`finance-news.m3u`

## 实测结论

| 分类 | 条数 | 说明 |
|---|---|---|
| ✅ 直连可用 | **34 条** | 本机可直连，**可直接导入 Fred TV** |
| 🟡 需代理 | 16 条 | 大陆直连不通，须走代理；**Flatpak 沙箱里的 Fred TV 播不了** |
| ❌ 黑名单 | 若干 | 见下 |

验证方法：不只测 HTTP 状态，而是**拉取 HLS 清单里最后 2 个分片，确认单分片 > 5KB 真实数据**。

---

## ❌ 关于 MSNBC 与 Bloomberg 的实话

### MSNBC：没有公开流

**iptv-org 全库只有 2 条 MSNBC 记录**（`MSNBC`、`MSNBC International`），**均为空壳、无任何可用流地址**。

原因：MSNBC 是纯有线付费频道，**没有任何公开的免费直播流**。它在 iptv-org 里只是一个"频道条目"，用来给 EPG 做 id 匹配。

**最佳替代：`NBC News NOW`**（NBC 官方免费 FAST 频道，1080p）——同属 NBC 系、新闻定位相近，本机直连可用，已放进文件。

### Bloomberg：官方流需代理，但有直连中继

| 来源 | 直连 | 代理 | 结论 |
|---|---|---|---|
| Bloomberg 官方 manifest（`bloomberg.com/media-manifest/...`） | ❌ 000（DNS 被墙） | ✅ 分片 1.2 MB | 需代理 |
| 美国中继 `23.237.104.106:8080/USA_BLOOMBERG` | ✅ 分片 2.3 MB | ✅ 2.9 MB | **直连可用** |

所以文件里放了：

- `Bloomberg TV（美国·中继）` → **直连**，可进 Fred TV
- `Bloomberg TV Asia / Europe / Originals / TV+ 4K / Politics` → 走官方 manifest，**需代理**

Bloomberg 的官方流地址是按地区分的，挺规整：

```
https://bloomberg.com/media-manifest/streams/us.m3u8       # 美国
https://bloomberg.com/media-manifest/streams/eu.m3u8       # 欧洲
https://bloomberg.com/media-manifest/streams/asia.m3u8     # 亚洲
https://bloomberg.com/media-manifest/streams/aus.m3u8      # 澳洲
https://bloomberg.com/media-manifest/streams/politics.m3u8 # 政治
```

---

## ✅ 直连可用清单（34 条）

### 财经 · Bloomberg
- Bloomberg TV（美国·中继）
- Bloomberg TV Mongolia

### 财经 · CNBC（12 条，最齐全）
- CNBC（美国，标注 Geo-blocked 但直连可拉流）
- **CNBC UK**（1080p，已用 mpv 真解码验证 ✅）
- CNBC Arabiya（1080p）
- CNBC-e（土耳其）
- CNBC TV18 / TV18 Prime HD（印度）
- CNBC Awaaz / CNBC Bajar（印度方言）
- CNBC Mongolia

### 财经 · 其他
- Yahoo! Finance
- Reuters TV（1080p，注：本机经 AMAGI 平台时广告注入环节可能失败）
- Zee Business、Pro Business、News Capital Market、BFM Business
- Al Arabiya Business、Atameken Business

### 新闻 · 美国
- **NBC News NOW**（MSNBC 免费替代）

### 新闻 · 国际
- Al Jazeera English
- DW English（德国之声）
- France 24 English
- Sky News HD / Arabia 系列（7 条）
- Arirang TV（韩国）系列
- CNBC[Geo-blocked]

---

## 🟡 需代理清单（16 条）

`Bloomberg TV Asia / Europe / Australia / TV+ 4K / Originals / Politics / Live Event 系列`、`Class CNBC`、`Sky News`（英国本土）、`Al Jazeera English HD`、`Business Rockstars`、`Aleph Business`、`NW Economie`

**注意**：这些用 `flatpak run` 的 Fred TV 播不了——Flatpak 沙箱拿不到宿主代理设置。要在宿主 VLC/mpv 里配好代理才能看。

---

## 使用方法

```bash
# Fred TV：导入直连部分即可
# Sources → M3U File → ~/iptv-playlists/finance-news.m3u
# （「需代理」那些条目在 Fred TV 里点了会失败，属预期）

# 宿主 mpv 带代理看 Bloomberg 官方流：
mpv --http-proxy=http://<proxy-host>:<port> \
    "https://bloomberg.com/media-manifest/streams/us.m3u8"
```

## 复测方法（源会变动，建议定期重跑）

文件对应的验证脚本思路：**取 HLS 清单 → 选最后 2 个分片 → 单分片 > 5KB 即算可用**。

⚠️ 两个坑：
1. **不要密集并发测**——源站会限流，把活源误判成死链（我踩过）。
2. **HLS 清单要取"最后"的分片**——财经台常是低频画面，分片小；且直播清单开头可能是过期分片。
