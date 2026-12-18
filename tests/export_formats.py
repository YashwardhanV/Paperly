"""Validate the UI journey's real exports. Test dependencies live outside the package."""
import ctypes as C
from pathlib import Path
import struct
import subprocess
import sys

import pymupdf
import pypdfium2 as pdf
import pypdfium2.raw as raw

from export_ui import validate_epub


def inspect_pdf(root, name):
    file = root / (name+".pdf")
    doc = pymupdf.open(file)
    other = pdf.PdfDocument(file)
    assert len(doc) == len(other) == (3 if name=="book" else 1)
    n = int(name=="book")
    if n:
        assert [link["page"] for link in doc[0].get_links()] == [1,2]
        assert [row[2] for row in doc.get_toc()] == [2,3]
        assert [item.get_dest().get_index() for item in other.get_toc()] == [1,2]
    for j in range(n,len(doc)):
        phrase = "Printed code" if j == n else "First phrase"
        if n:
            title = "Second story" if j==1 else "First phrase"
            assert doc[j].get_text().count(title)==1
        assert doc[j].search_for(phrase) and phrase in doc[j].get_text()
        text = other[j].get_textpage()
        assert phrase in text.get_text_range()
        assert text.search(phrase).get_next()
        if j!=n:
            for key in ["नमस्ते", "😃", "path::a", "Final line"]:
                assert key in doc[j].get_text() and key in text.get_text_range()
            print("Arabic extraction in PDFium:",repr(text.get_text_range().split("😃")[-1].splitlines()[0]))
    page = other[n]
    expected = (root/(name+".page")).read_bytes()
    count, height = struct.unpack_from("<ii",expected)
    assert count == len(doc)
    assert abs(page.get_width() - (612 if n else 595.276)) < .01
    assert abs(page.get_height() - (792 if n else 841.89)) < .01
    pixels = (C.c_ubyte * (1050*height*4))()
    C.memset(pixels,255,C.sizeof(pixels))
    bmp = raw.FPDFBitmap_CreateEx(1050,height,4,pixels,1050*4)
    raw.FPDF_RenderPageBitmap(bmp,page,0,0,1050,height,0,1)
    raw.FPDFBitmap_Destroy(bmp)
    assert expected[8:] == bytes(pixels)
    print(name, "PDF preview equals saved page, MuPDF and PDFium search and extraction passed")


def inspect_epub(root, name, checker):
    file = root/(name+".epub")
    validate_epub(file, 1+int(name=="book"))
    subprocess.run(["java","-jar",checker,file],check=True)
    doc = pymupdf.open(file)
    for width, size, line in [(320,20,1.8),(850,12,1.3)]:
        pymupdf.mupdf.fz_set_user_css("body{line-height:"+str(line)+";}")
        doc.layout(width=width,height=500,fontsize=size)
        text = "\n".join(p.get_text() for p in doc)
        assert "Printed code" in text
        if name=="book":
            assert "Final line" in text and "path::a" in text
            assert len(doc.get_toc())==2
        print(name, "MuPDF reflow", width, size, line, len(doc), "pages")
    pymupdf.mupdf.fz_set_user_css("")


if __name__ == "__main__":
    for base in ("single","book"):
        inspect_pdf(Path(sys.argv[1]),base)
        inspect_epub(Path(sys.argv[1]),base,sys.argv[2])
