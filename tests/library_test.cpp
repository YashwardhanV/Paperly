#include "store.h"
#include "editor_document.h"
#include "sqlite.h"

#include <chrono>
#include <iostream>
#include <set>

using namespace paperly;
namespace fs = std::filesystem;

void check(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
}

void navigation(const fs::path& path) {
    Store store(path);
    const auto java = store.organize(0,{Mutation::create,0,"Java"});
    const auto travel = store.organize(0,{Mutation::create,0,"Travel"});
    store.organize(0,{Mutation::bookUp,travel});
    store.organize(0,{Mutation::rename,travel,"Trips"});
    check(browse(path,{}).books.at(1).title == "Trips","notebook order");
    store.setDefaults(java,{Face::mono,Ink::plum});
    Note note{0,0,"demo","Heading\n📝 हिंदी Java C++ map::at\n","Heading"};
    note.manualTitle = "Practice OR quiz";
    note.annotations = {{8,false,"read"},{11,true,"Which language?"}};
    note.appearance = Appearance{Face::handwriting,Ink::blue};
    note = store.save(note,"a");
    store.organize(note.id,{Mutation::move,java});
    auto live = store.load(note.id).value();
    check(live.appearance == note.appearance && live.notebook == java && store.defaults(java).face == Face::mono,"move style");
    check(browse(path,{1,"Java"}).hits.empty(),"moved hit");
    const auto h = browse(path,{java,"Java"}).hits.at(0);
    check(h.block == note.blocks.at(1) && h.offset == 9 && h.match == u"Java" && h.title == note.manualTitle,"indexed UTF16");
    check(browse(path,{java,"हिंदी"}).hits.at(0).match == u"हिंदी","Hindi");
    check(browse(path,{java,"map::at",SearchMode::literal}).hits.at(0).offset == 18,"literal");
    check(browse(path,{java,"OR",SearchMode::words,Scope::titles}).hits.size() == 1,"safe operator");
    check(browse(path,{java,"Pra",SearchMode::prefix}).hits.size() == 1,"prefix");
    check(browse(path,{java,"\" * ("}).hits.empty(),"unsafe syntax");
    store.trash(live.id,true);
    check(browse(path,{0,"Java"}).hits.empty() && browse(path,{-1,"Java"}).hits.size() == 1,"trash");
    store.trash(live.id,false);
    check(browse(path,{java,"Java"}).hits.size() == 1,"restore");
    EditorDocument doc;
    doc.reset(u"Heading\n📝 हिंदी Java C++ map::at\n",live.blocks,{},live.styles,live.annotations);
    std::u16string prefix;
    std::string utf8;
    for (int i=0; i<100; ++i) { prefix += u"x\n"; utf8 += "x\n"; }
    doc.replace({8,8},prefix,{8,8});
    check(doc.annotations()[0].at == 208 && doc.annotations()[1].at == 211,"100 lines above");
    live.body.insert(8,utf8);
    live.annotations = doc.annotations();
    live.blocks = doc.blocks();
    live.styles = doc.styles();
    live = store.save(live,"b");
    doc.acknowledge(doc.blocks(),live.blocks);
    store.checkpoint(live.id);
    check(store.load(live.id)->annotations == live.annotations,"saved anchors");
    doc.replace({211,211},u"\n",{211,211});
    check(doc.annotations()[1].at == 212,"split");
    doc.replace({211,212},u"",{211,212});
    check(doc.annotations()[1].at == 211,"merge");
    const int end = static_cast<int>(doc.text().size())-1;
    doc.replace({208,end},u"",{208,end});
    check(doc.annotations()[0].at < 0 && doc.annotations()[1].context.starts_with(u"📝"),"detached");
    TextRange sel;
    check(doc.undo(sel) && doc.annotations() == live.annotations,"undo attachment");
    check(doc.redo(sel) && doc.annotations()[0].at < 0,"redo attachment");
    auto erased = live;
    erased.body = "Heading\n" + utf8 + "\n";
    erased.annotations = doc.annotations();
    erased.manualTitle = "Replaced";
    erased = store.save(erased,"c");
    check(store.load(live.id)->annotations == erased.annotations && browse(path,{java,"Java"}).hits.empty(),"detached save");
    check(browse(path,{java,"Practice"}).hits.empty(),"title reindex");
    store.organize(0,{Mutation::bookDown,travel});
    const auto restored = store.restoreVersion(live.id,store.revisions(live.id).front().id,"d");
    check(restored.annotations == live.annotations && restored.body == live.body &&
          restored.manualTitle == live.manualTitle && restored.notebook == java,"revision anchors");
    check(browse(path,{java,"Java"}).hits.at(0).block == restored.blocks.at(101),"revision destination");
    auto second = store.save(Note{0,0,"second","Shop","Shop"},"e");
    store.organize(second.id,{Mutation::move,java});
    store.organize(second.id,{Mutation::up,java});
    store.trash(second.id,true);
    store.trash(second.id,false);
    check(browse(path,{java}).hits.at(0).note == second.id,"restore order");
    store.organize(0,{Mutation::discard,java});
    check(!store.load(second.id) && browse(path,{-1}).hits.size() == 2,"discard book");
    store.trash(second.id,false);
    check(store.load(second.id)->notebook == 1,"Inbox fallback");
    store.organize(second.id,{Mutation::move,travel});
    store.organize(0,{Mutation::remove,travel});
    check(store.load(second.id)->notebook == 1,"transfer book");
    store.backup(path/"test.db");
    store.emptyTrash();
    check(browse(path,{-1,"Java"}).hits.empty(),"purge index");
    Store::restore(path,path/"test.db");
    Store copy(path);
    copy.trash(live.id,false);
    check(copy.load(live.id)->annotations == live.annotations && browse(path,{0,"Java"}).hits.size() == 1,"backup restore");
}

void paging(const fs::path& path) {
    Store store(path);
    for (int i=0; i<107; ++i)
        store.save(Note{0,0,std::to_string(i),"Match body","Match title"},"save");
    for (LibraryQuery query : {LibraryQuery{1}, LibraryQuery{}, LibraryQuery{0,"Match"},
                               LibraryQuery{0,"Match",SearchMode::literal}}) {
        std::set<std::pair<NoteId,BlockId>> seen;
        for (;;) {
            const auto page = browse(path,query);
            check(!page.hits.empty() && (!page.more || page.hits.size() == (query.text.empty()?50:25)), "page limit");
            for (const auto& h : page.hits) check(seen.emplace(h.note,h.block).second,"duplicate");
            if (!page.more) break;
            query.after = page.hits.back().cursor;
        }
        check(seen.size() == (query.text.empty()?107:214),"skipped row");
    }
    // A deleted hit at the end of a page must not hide a later live hit.
    const auto ranked = browse(path,{0,"Match",SearchMode::words,Scope::body});
    store.trash(ranked.hits.back().note,true);
    for (const auto mode : {SearchMode::words, SearchMode::prefix}) {
        LibraryQuery all{0,"Match",mode,Scope::body}, inbox{1,"Match",mode,Scope::body};
        std::size_t total{};
        for (;;) {
            const auto fast = browse(path,all);
            const auto reference = browse(path,inbox);
            check(fast.more == reference.more && fast.hits.size() == reference.hits.size(),"filtered lookahead");
            for (std::size_t i=0; i<fast.hits.size(); ++i) {
                const auto& h = fast.hits[i];
                check(h.cursor == reference.hits[i].cursor && h.note == reference.hits[i].note &&
                      h.match == u"Match" && h.note != ranked.hits.back().note,"filtered rank");
            }
            total += fast.hits.size();
            if (!fast.more) break;
            inbox.after = all.after = fast.hits.back().cursor;
        }
        check(total == 106,"filtered count");
    }
    bool cancelled{};
    try { browse(path,{0,"absent",SearchMode::literal},[]{ return true; }); }
    catch (const StoreError&) { cancelled = true; }
    check(cancelled,"cancel scan");
}

int main() {
    const auto path = fs::temp_directory_path()/("paperly-library-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        navigation(path);
        paging(path/"pages");
        fs::remove_all(path);
        std::cout << "Library navigation, annotations, search and paging passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << " at " << path << '\n';
        return 1;
    }
}
