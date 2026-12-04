#!/usr/bin/env python3
"""
VRM の動作確認用サンプルを data/samples/ へ取得する。

モデルはこのリポジトリには入れず、VRM コンソーシアムの公式リポジトリ
(https://github.com/vrm-c/vrm-specification の samples/) から固定コミットで取ってくる。
どれも VRM Public License 1.0 で再配布が許されているもの (各モデルのライセンスは
README.md の「サンプル」節と、取得元の samples/<名前>/README.md を参照)。

    python fetch_samples.py          # 既定のセット (Seed-san と軽い試験モデル 3 本、約 11MB)
    python fetch_samples.py --all    # 上に加えて VRM1_Constraint_Twist_Sample (約 10MB)
    python fetch_samples.py --list   # 一覧だけ表示

取得後は viewer.tjs で表示できる (startup.tjs が samples/ を自動パスに足す):

    krkrz64 <data> -readencoding=UTF-8 -vrm=Seed-san

Python 3 の標準ライブラリだけで動く (Windows / macOS / Linux)。
"""

import argparse
import hashlib
import os
import sys
import urllib.request

COMMIT = "94e82dd346fa6cf0337c4421728640e5252dd38e"
BASE = "https://raw.githubusercontent.com/vrm-c/vrm-specification/" + COMMIT + "/samples/"

# (ファイル名, 取得元の samples/ 以下のパス, 大きさ, sha256, 既定で取るか, 説明)
SAMPLES = [
    ("Seed-san.vrm", "Seed-san/vrm/Seed-san.vrm", 10917800,
     "624d0d554bc205bbdc33e22a68a2c3c20edebb3e573011ead8878a65e5329b23", True,
     "VirtualCast, Inc. / MToon・PBR・SpringBone・Constraint・表情 (モーフ / UV 変形)・視線 (クレジット表記が必要)"),
    ("VRMC_materials_mtoon_UV_Animation_Test.vrm",
     "VRMC_materials_mtoon_UV_Animation_Test/vrm/VRMC_materials_mtoon_UV_Animation_Test.vrm", 61732,
     "23933c7aa9f2b1515bf44835d50080baa8d9698202cf20eb652f28c3d4537c81", True,
     "pixiv Inc. / MToon の UV アニメーション"),
    ("VRMC_vrm_expressions_isBinary_Overrides.vrm",
     "VRMC_vrm_expressions_isBinary_Overrides/vrm/VRMC_vrm_expressions_isBinary_Overrides.vrm", 21184,
     "574171bca604608dd8b3197b3424d4b46b1ca0e8a417c4ab5547c011439a4fda", True,
     "pixiv Inc. / 表情の isBinary による上書き"),
    ("VRMC_vrm_expressions_isBinary_Overridden.vrm",
     "VRMC_vrm_expressions_isBinary_Overridden/vrm/VRMC_vrm_expressions_isBinary_Overridden.vrm", 20156,
     "cbcc19d23f98fbe4a70d20387cb745b28135265240c6922b74213285db1ef8af", True,
     "pixiv Inc. / 表情の isBinary が上書きされる側"),
    ("VRM1_Constraint_Twist_Sample.vrm",
     "VRM1_Constraint_Twist_Sample/vrm/VRM1_Constraint_Twist_Sample.vrm", 10776032,
     "12c2b97e95e700783a6a550dc0eee2d7880aeedccef9ae67bc4c5a2f0f2631a2", False,
     "pixiv Inc. / MToon・SpringBone・Constraint (Roll / Aim)・視線 (ボーン)"),
]


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_ok(path, size, digest):
    return os.path.isfile(path) and os.path.getsize(path) == size and sha256_of(path) == digest


def fetch(name, src, size, digest, outdir):
    path = os.path.join(outdir, name)
    if is_ok(path, size, digest):
        print("ok      " + name)
        return True
    tmp = path + ".part"
    print("fetch   " + name + " (" + str(size // 1024) + " KB)")
    try:
        with urllib.request.urlopen(BASE + src) as r, open(tmp, "wb") as f:
            while True:
                chunk = r.read(1 << 20)
                if not chunk:
                    break
                f.write(chunk)
    except Exception as e:
        print("  失敗: " + str(e))
        if os.path.exists(tmp):
            os.remove(tmp)
        return False
    if not is_ok(tmp, size, digest):
        print("  失敗: 大きさか sha256 が一致しない")
        os.remove(tmp)
        return False
    os.replace(tmp, path)
    return True


def main():
    ap = argparse.ArgumentParser(description="VRM の動作確認用サンプルを data/samples/ へ取得する")
    ap.add_argument("--all", action="store_true", help="既定外のサンプルも取る")
    ap.add_argument("--list", action="store_true", help="一覧だけ表示する")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "samples"),
                    help="出力先 (既定: このスクリプトの隣の samples/)")
    args = ap.parse_args()

    if args.list:
        for name, _, size, _, default, desc in SAMPLES:
            print(("* " if default else "  ") + name + " (" + str(size // 1024) + " KB) " + desc)
        print("(* は既定で取得。取得元: " + BASE + ")")
        return 0

    os.makedirs(args.out, exist_ok=True)
    ok = True
    for name, src, size, digest, default, _ in SAMPLES:
        if default or args.all:
            ok = fetch(name, src, size, digest, args.out) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
