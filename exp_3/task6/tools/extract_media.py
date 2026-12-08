import zipfile, sys
from pathlib import Path
base = Path("实验3/任务6--智能小车数据采集能力实现--光照、可燃气体、气压、PM2.5数据采集")
outroot = Path("exp_3/task6/docs/media")
for docx in base.glob("*.docx"):
    out = outroot / docx.stem
    out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(docx) as z:
        n = 0
        for name in z.namelist():
            if name.startswith("word/media/"):
                data = z.read(name)
                (out / Path(name).name).write_bytes(data)
                n += 1
    print(docx.stem, n)
