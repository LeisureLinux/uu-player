#!/usr/bin/env python3
"""curl 深度验证 M3U 频道: 检查清单可达 + HLS 首分片有真实数据."""
import re, subprocess, os, sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from urllib.parse import urljoin

FILES = [
    ("iptv-org", os.path.expanduser("~/iptv-playlists/iptv-org-CN.m3u")),
    ("suxuang",  os.path.expanduser("~/iptv-playlists/suxuang-ipv4.m3u")),
]
OUT = os.path.expanduser("~/iptv-playlists/verified-CN.m3u")
LOG = "/tmp/verify-progress.log"
ATTR_RE = re.compile(r'([\w-]+)="([^"]*)"')
KEEP = re.compile(r'央视|CCTV|卫视|凤凰|新闻|纪录|少儿|教育|CGTN')

def parse_m3u(path, source):
    entries, pending = [], None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("#EXTINF"):
                attrs = dict(ATTR_RE.findall(line.split(",", 1)[0])) if "," in line else {}
                name = line.split(",", 1)[1].strip() if "," in line else attrs.get("tvg-name", "")
                pending = {"source": source, "name": name, "attrs": attrs,
                           "group": attrs.get("group-title", "")}
            elif pending is not None and line and not line.startswith("#"):
                url = line.strip()
                if url.startswith(("http://", "https://")):
                    pending["url"] = url
                    pending["ua"] = pending["attrs"].get("http-user-agent", "")
                    entries.append(pending)
                pending = None
    return entries

def curl(args, timeout=8):
    try:
        r = subprocess.run(["curl", "-sL", "--max-time", str(timeout), "-r", "0-65535",
                            "-o", "/tmp/vseg.tmp", "-w", "%{http_code} %{content_type} %{size_download} %{url_effective}",
                            "-A", args.get("ua") or "Lavf/60.0"] + [args["url"]],
                           capture_output=True, text=True, timeout=timeout + 4)
        parts = r.stdout.split(" ", 3)
        code, ctype, size, eff = parts[0], parts[1], int(parts[2] or 0), parts[3] if len(parts) > 3 else args["url"]
        return code, ctype, size, eff
    except Exception:
        return "000", "", 0, args["url"]

def deep_check(e):
    for attempt in (1, 2):  # 重试一次
        code, ctype, size, eff = curl(e)
        if code in ("200", "206") and size > 0:
            with open("/tmp/vseg.tmp", "rb") as f: head = f.read(4096)
            # HLS 清单: 还要拉第一个真实分片
            if head.lstrip().startswith(b"#EXTM3U"):
                try:
                    text = head.decode("utf-8", "replace")
                    # 取清单内第一个非注释行(相对或绝对URL)
                    seg = next((l.strip() for l in text.splitlines() if l.strip() and not l.startswith("#")), None)
                    if seg:
                        base = eff if "#EXTM3U" in text else e["url"]
                        seg_url = urljoin(base, seg)
                        c2, t2, s2, _ = curl({"url": seg_url, "ua": e["ua"]}, timeout=8)
                        if c2 in ("200", "206") and s2 > 1024:
                            return True
                except Exception:
                    pass
                return False  # 清单在但没有可拉的分片
            # 二进制媒体流(TS/fMP4/FLV): 有数据且非HTML
            if not head[:200].lower().lstrip().startswith((b"<html", b"<!doctype", b"<?xml")):
                return True
        e = dict(e)  # retry
    return False

def norm_name(n):
    n = re.sub(r'\((?:\d{3,4}[pK]|SD|HD|FHD|UHD)\)', '', n, flags=re.I)
    return re.sub(r'[\s_\-.·]', '', n).lower()

iptv = parse_m3u(FILES[0][1], "iptv-org")
sx = parse_m3u(FILES[1][1], "suxuang")
candidates = iptv + sx  # 全量扫描(不再只筛央视/卫视分组)

seen, deduped = set(), []
for e in candidates:
    key = norm_name(e["attrs"].get("tvg-name") or e["name"])
    if key and key in seen: continue
    seen.add(key); deduped.append(e)
candidates = deduped
print(f"待验证 {len(candidates)} 条 (iptv-org {sum(1 for c in candidates if c['source']=='iptv-org')} / suxuang {sum(1 for c in candidates if c['source']=='suxuang')})", flush=True)

ok_list = []
with ThreadPoolExecutor(max_workers=10) as ex:
    futs = {ex.submit(deep_check, e): e for e in candidates}
    for i, f in enumerate(as_completed(futs), 1):
        e = futs[f]
        ok = f.result()
        ok_list.append((e, ok))
        with open(LOG, "a") as lg:
            lg.write(f"{'OK ' if ok else 'DEAD'} [{e['source']}] {e['name']}\n")
        if i % 40 == 0:
            print(f"进度 {i}/{len(candidates)}, 存活 {sum(1 for _,o in ok_list if o)}", flush=True)

results = [e for e, ok in ok_list if ok]
def sortkey(e):
    n = e["attrs"].get("tvg-name") or e["name"]; g = e["group"]
    if "CCTV" in n.upper() or "央视" in g: return (0, 0, n)
    if "CGTN" in n.upper(): return (0, 1, n)
    if "卫视" in n or "卫视" in g: return (1, 0, n)
    return (2, g, n)
results.sort(key=sortkey)

with open(OUT, "w", encoding="utf-8") as f:
    f.write('#EXTM3U x-tvg-url="http://epg.51zmt.top:8000/e.xml"\n')
    f.write('# curl深度验证版(清单+首分片实测) 生成于 2026-10-03\n')
    for e in results:
        a = e["attrs"]; parts = ["#EXTINF:-1"]
        if a.get("tvg-id"): parts.append(f'tvg-id="{a["tvg-id"]}"')
        if a.get("tvg-name"): parts.append(f'tvg-name="{a["tvg-name"]}"')
        if a.get("tvg-logo"): parts.append(f'tvg-logo="{a["tvg-logo"]}"')
        parts.append(f'group-title="{e["group"] or "其他"} · {e["source"]}"')
        # 属性之间用空格分隔, 最后一个逗号后才是频道名(不能把属性用逗号连接!)
        f.write(" ".join(parts) + f",{e['name']}\n")
        if e.get("ua"): f.write(f'#EXTVLCOPT:http-user-agent={e["ua"]}\n')
        f.write(e["url"] + "\n")
print(f"完成! 验证通过 {len(results)}/{len(candidates)} -> {OUT}", flush=True)
