"""Inspect Kindle Previewer's output using only the synthetic Phase Six fixtures."""
from pathlib import Path
import sys
import subprocess
import shutil
import tempfile
import zipfile

folder = Path(sys.argv[1]).resolve()
if len(sys.argv)>2:
    folder.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder.parent) as staging:
        for name in ("single","book","split"):
            shutil.copyfile(folder.parent/"export"/(name+".epub"),Path(staging)/(name+".epub"))
        subprocess.run([Path(sys.argv[2]).resolve(),staging,"--convert","--qualitychecks",
                        "--output",folder,"--locale","en"],check=True,timeout=360)

for name, samples in [('single', ['Second story', 'Printed code']),
                      ('book', ['First phrase', 'Second story', 'Final line', 'नमस्ते']),
                      ('split', ['My heading', 'Unique last paragraph'])]:
    stem = name + '_epub'
    report = (folder/'Logs'/(stem+'_QualityReport.csv')).read_text(encoding="utf-8-sig")
    assert "No issues found" in report, report
    with zipfile.ZipFile(folder/'KPF'/(stem+'.kpf')) as z:
        assert z.testzip() is None
        assert z.read('book.epub') == (folder.parent/'export'/(name+'.epub')).read_bytes()
        # Check the converted content independently of the embedded source EPUB.
        data = z.read("resources/book.kdf")
        for phrase in samples:
            assert phrase.encode('utf8') in data, (name,phrase)
        print(name, "Kindle import and converted text samples passed")
