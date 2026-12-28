# SPDX-License-Identifier: Apache-2.0
"""沿升级链查询 Onyx 官方更新接口（只取元数据，不下载，不发送设备标识）。

接口先返回全量包；带上某版本的指纹再查，才会给出后续的增量包，
所以只查一次会漏掉更新的版本。

usage: ota_query.py <model> [起始指纹]
"""
import json, sys, urllib.parse, urllib.request

HOSTS = {"海外": "http://data.onyx-international.cn", "国内": "http://cn-data.onyx-international.cn"}


def query(host, model, lang, fp):
    where = {"buildNumber": int(fp.split("/")[4].split(":")[0]) if fp else 0, "buildType": "user",
             "deviceMAC": "", "lang": lang, "model": model, "submodel": "", "fingerprint": fp}
    url = f"{host}/api/firmware/update?where=" + urllib.parse.quote(json.dumps(where, separators=(",", ":")))
    body = urllib.request.urlopen(url, timeout=30).read()
    return json.loads(body) if body.strip() else None


model, start = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ""
for name, host in HOSTS.items():
    for lang in ("en_US", "zh_CN"):
        print(f"== {model} {name} {lang}")
        fp, seen = start, set()
        while fp not in seen:
            seen.add(fp)
            r = query(host, model, lang, fp)
            if not r:
                print("   没有更新的版本"); break
            print(f"   {r['fingerprint'].split(':')[1]}  {r['size']} 字节  md5 {r['md5']}  {r['createdAt'][:10]}\n      {r['downloadUrlList'][0]}")
            fp = r["fingerprint"]
