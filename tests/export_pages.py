"""Check all PDF presets, repeated titles, wrapping, links spanning contents pages and preview pixels."""
import sqlite3
import sys
import subprocess
import tempfile
import uuid
from pathlib import Path
from contextlib import closing

import pymupdf
import pypdfium2


def create_fixture(path, letter, dark):
    # This is the version 1 read contract of the helper. The UI test covers the writer.
    with closing(sqlite3.connect(path)) as db, db:
        db.executescript("""
          CREATE TABLE options(version,format,questions,lf,letter,dark,ruled,handwriting,notebook,title,author,locale,id);
          CREATE TABLE chapters(seq,id,rev,title,appearance);
          CREATE TABLE paragraphs(chapter,seq,block,role,alignment,depth,body);
          CREATE TABLE runs(chapter,seq,start,stop,kind,target,name);
          CREATE TABLE questions(chapter,seq,offset,label);
        """)
        db.execute("INSERT INTO options VALUES(1,1,1,0,?,?,1,?,1,'Across pages','Paperly','en-IN',?)",
                   (letter,dark,not letter,str(uuid.uuid4())))
        for n in range(1,27):
            title = f"Heading {n:02}"
            db.execute("INSERT INTO chapters VALUES(?,?,1,?,'')",(n,n,title))
            lines = [(1,0,title)]
            if n==1:
                lines += [(0,0,"The quick grey fox · नमस्ते · שלום · 🙂"),(4,0,"First item"),
                          (4,1,"Second item"),(5,0,"A short quote"),(6,0,"return values[index];"),
                          (6,0,"x"*2400),(2,0,"Next heading"),(0,0,"Body text. "*95)]
                db.execute("INSERT INTO questions VALUES(1,2,2,'Which example?')")
                db.execute("INSERT INTO runs VALUES(1,2,0,9,2,0,'')")
                # Links: to a chapter of this book, across a line break, and to a note outside it.
                db.execute("INSERT INTO runs VALUES(1,2,4,14,3,20,'Heading 20')")
                db.execute("INSERT INTO runs VALUES(1,9,0,180,3,3,'Heading 03')")
                db.execute("INSERT INTO runs VALUES(1,5,2,7,3,0,'Elsewhere')")
            if n==2:
                lines += [(7,0,"Open task that is long enough to wrap onto a second line. "*3),
                          (8,1,"Done task"),(7,0,"שלום עולם")]
            for seq, (role,depth,body) in enumerate(lines,1):
                db.execute("INSERT INTO paragraphs VALUES(?,?,?,?,0,?,?)",(n,seq,seq,role,depth,body))


def verify(exe,output,letter,dark):
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        base=Path(tmp)
        create_fixture(base/"job.db",letter,dark)
        subprocess.run([exe],cwd=base,check=True,creationflags=subprocess.CREATE_NO_WINDOW,timeout=60)
        doc=pymupdf.open(stream=(base/"result").read_bytes(),filetype="pdf")
        other=pypdfium2.PdfDocument((base/"result").read_bytes())
        toc=doc.get_toc()
        assert len(toc)==26 and toc[0][2]==3
        links=[item["page"] for page in (doc[0],doc[1]) for item in page.get_links()]
        assert links==[item[2]-1 for item in toc]==[item.get_dest().get_index() for item in other.get_toc()]
        inner=[(item["page"],item["from"]) for j in range(2,toc[1][2]-1) for item in doc[j].get_links()]
        # Two areas each: one where the italic ends inside the link, one for each line of the other.
        assert [n for n,_ in inner]==[toc[19][2]-1]*2+[toc[2][2]-1]*2, inner
        first=inner[0][1]|inner[1][1]
        assert doc[2].get_textbox(first+(-1,-1,1,1)).strip()=="quick grey", doc[2].get_textbox(first)
        for _,title,number in toc:
            assert doc[number-1].get_text().count(title)==1
        body=[doc[j] for j in range(2,toc[1][2]-1)]
        assert all(p.get_fonts() for p in body)
        text="".join(p.get_text() for p in body)
        assert 'return values[index];' in text and 'Which example?' in text
        assert ''.join(text.split()).count("x"*2400)==1
        assert other[2].get_textpage().search("return values[index];").get_next()
        # Tasks have a drawn box: open, done and nested, and on the right of right-to-left text.
        sheet=doc[toc[1][2]-1]
        boxes=sorted((d["rect"] for d in sheet.get_drawings()
                      if abs(d["rect"].width-9)<.5 and abs(d["rect"].height-9)<.5),key=lambda r:r.y0)
        assert len(boxes)==3 and abs(boxes[1].x0-boxes[0].x0-17)<.5, boxes
        for box, word in zip(boxes,("Open","Done","שלום")):
            hit=min((w for w in sheet.get_text("words") if w[1]<=box.y1 and w[3]>=box.y0),
                    key=lambda w:min(abs(w[0]-box.x1),abs(box.x0-w[2])))
            assert min(abs(hit[0]-box.x1),abs(box.x0-hit[2]))<9, (word,hit,box)
        assert boxes[2].x0>sheet.rect.width/2
        for p in body:
            assert all(word[0]>=48 and word[2]<p.rect.width-45 for word in p.get_text("words"))
        name=("letter" if letter else "a4")+("-dark" if dark else "-light")
        pixmap=body[0].get_pixmap()
        assert (pixmap.pixel(2,2)[0]<50)==bool(dark)
        pixmap.save(str(output/(name+".png")))
        sheet.get_pixmap(dpi=110).save(str(output/(name+"-tasks.png")))
        print(name, len(doc), "pages, 26 chapter destinations, nested lists, tasks and 2400-character code passed")


if __name__=="__main__":
    folder=Path(sys.argv[2]).resolve()
    folder.mkdir(exist_ok=True,parents=True)
    for letter in (0,1):
        for dark in (0,1):
            verify(Path(sys.argv[1]).resolve(),folder,letter,dark)
