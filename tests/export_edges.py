"""Save barrier retry, detached questions, selected scope and split chapters."""
from contextlib import closing
from pathlib import Path
import sys
import sqlite3
import shutil
import subprocess
import zipfile

from capture import Harness, state, post, send, WM_COMMAND, get_item, find_window, until, text
from library_ui import accept, choose, dialog
from export_ui import start, ready, validate_epub


def check(h, checker):
    app = h.launch()
    f = h.frame(app)
    state(f, "New note")
    with closing(sqlite3.connect(h.database)) as db:
        db.execute("BEGIN IMMEDIATE")
        h.paste(f, "Retain after retry")
        post(f, WM_COMMAND, 221, 0)
        state(f, "Inbox is busy")
        assert not find_window("#32770", "Export from Paperly")
        db.rollback()
    setup = dialog(f, 204, "Export from Paperly")
    until(lambda: text(get_item(setup, 414)), "options")
    accept(setup, 1)
    view = until(lambda: find_window("#32770", "Paperly export"), "preview")
    ready(view)
    assert text(get_item(view,423)) == "Retain after retry"
    accept(view, 2)
    h.close(app,f)
    print("Save error blocks export, Retry exports the acknowledged text.")
    with closing(sqlite3.connect(h.database)) as db, db:
        db.execute("INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context) VALUES(1,0,NULL,0,1,'Detached question','context')")
        db.execute("""INSERT INTO notes(id,notebook_id,client_draft_id,derived_title,rev,last_batch_id,activity,sort_key)
                      VALUES(2,1,'other','Long chapter',1,'test',0,2048)""")
        parts = ["My heading","item","subitem","quote","call home","pay the rent <now>","open parent","done child","x = 1\t # "+("abc"*3000),"𠀀"]
        parts += ["example words "*70]*300+["Unique last paragraph"]
        kinds = ["heading2","list","list","quote","task","task","task","task","code","paragraph"]
        done, deep = {5, 7}, {2, 7}
        for i, part in enumerate(parts):
            db.execute("INSERT INTO blocks(id,note_id,sort_key,text_utf8,kind,depth,attr_json) VALUES(?,2,?,?,?,?,?)",
                       (100+i,i+1,part,kinds[i] if i<len(kinds) else "paragraph",int(i in deep),
                        '{"done":true}' if i in done else "{}"))
        db.execute("INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(103,0,5,3,'1')")
        db.execute("INSERT INTO block_identities SELECT id,note_id FROM blocks WHERE note_id=2")
        db.execute("INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16) VALUES(2,100,0,100,0)")
    stale=h.library/"exports"/"job-00000000-0000-0000-0000-000000000000"
    stale.mkdir()
    (stale/"paperly.job").touch()
    app=h.launch()
    f=h.frame(app)
    state(f,"Saved to Inbox")
    assert not stale.exists()
    d=dialog(f,221,"Export from Paperly")
    until(lambda:"Detached" in text(get_item(d,414)), "detached warning")
    choose(d,401,2)
    send(get_item(d,403),0x185,0,-1)
    send(get_item(d,403),0x185,1,1)
    send(d,WM_COMMAND,403+65536,get_item(d,403))
    assert "1 selected" in text(get_item(d,414)) and "Detached" not in text(get_item(d,414))
    accept(d,1)
    v=until(lambda:find_window("#32770","Paperly export"),"selection preview")
    ready(v)
    root,=(h.library/"exports").glob("job-*")
    assert (root/"result").read_bytes().decode()=="Long chapter\r\n\r\n"+"\r\n".join(
        ("[x] " if i in done else "[ ] " if kinds[i:i+1]==["task"] else "")+part+(" [[Retain after retry]]" if part=="quote" else "") for i, part in enumerate(parts))
    accept(v,2)
    print("Stale job cleanup, detached warning and subset passed.")
    v=start(f,2,1,study=1)
    ready(v)
    root,=(h.library/"exports").glob("job-*")
    file=h.evidence/"split.epub"
    shutil.copyfile(root/"result",file)
    markup=validate_epub(file,2)
    assert "Detached question" not in markup
    assert "<h2" in markup and "<ul><li" in markup and "item<ul>" in markup
    assert "<blockquote" in markup and "<pre" in markup and "Unique last paragraph" in markup
    for box, words in (("\u2610","call home"),("\u2611","pay the rent &lt;now&gt;"),("\u2610","open parent<ul>"),("\u2611","done child")):
        assert f' task">{box} {words}' in markup, words
    assert '<a href="c1p1.xhtml#c1">quote</a>' in markup or "<u>quote</u>" in markup, "a link to a note"
    with zipfile.ZipFile(file) as z:
        assert 'c2p2.xhtml' in z.namelist()
    accept(v,2)
    v=start(f,1,1)
    warning=ready(v,45)
    assert "Missing glyphs" in warning,warning
    accept(v,2)
    h.close(app,f)
    print("Split chapters, nesting, checklists, long code and PDF glyph warning passed.")
    if checker:
        subprocess.run(["java","-jar",checker,file],check=True,creationflags=subprocess.CREATE_NO_WINDOW)


if __name__=="__main__":
    with Harness(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()) as h:
        check(h,sys.argv[3] if len(sys.argv)>3 else None)
