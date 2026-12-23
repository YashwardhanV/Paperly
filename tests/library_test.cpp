#include "store.h"
#include "editor_document.h"
#include "sqlite.h"

#include <algorithm>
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
    Note tasks{0,0,"tasks","milk\neggs","milk"};
    tasks.styles = {{Role::task},{Role::task,Alignment::start,0,true}};
    tasks = store.save(tasks,"tasks");
    store.backup(path/"test.db");
    tasks.styles[1].done = false;
    store.save(tasks,"untick");
    store.emptyTrash();
    check(browse(path,{-1,"Java"}).hits.empty(),"purge index");
    Store::restore(path,path/"test.db");
    Store copy(path);
    copy.trash(live.id,false);
    check(copy.load(live.id)->annotations == live.annotations && browse(path,{0,"Java"}).hits.size() == 1,"backup restore");
    check(copy.load(tasks.id)->styles.at(1).done && !copy.load(tasks.id)->styles.at(0).done,"task state in a backup");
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

// U1 and U2: search-as-you-type, note list details, counts, rename by id and purge.
void listing(const fs::path& path) {
    Store store(path);
    const auto java = store.organize(0,{Mutation::create,0,"Java Notes"});
    Note first{0,0,"one","Collections Framework\nLists, sets and maps share one hierarchy.\nIterators walk them.\n",
               "Collections Framework"};
    first.notebook = java;
    first.annotations = {{0,false,"start"},{22,true,"Why a hierarchy?"},{30,true,"Which map?"}};
    first = store.save(first,"a");
    Note second{0,0,"two","Generics\nType parameters\n","Generics"};
    second.notebook = java;
    second = store.save(second,"b");
    store.save(Note{0,0,"three","Inbox only\n","Inbox only"},"c");

    // typing: a prefix match on the last word only.
    check(browse(path,{java,"Collections Frame",SearchMode::typing,Scope::titles}).hits.size() == 1,"typing last word");
    check(browse(path,{java,"Coll Framework",SearchMode::typing,Scope::titles}).hits.empty(),"typing earlier word whole");
    check(browse(path,{java,"Type param",SearchMode::typing}).hits.size() == 1,"typing body");

    LibraryQuery query{java};
    query.details = query.counts = true;
    auto page = browse(path,query);
    check(page.hits.size() == 2 && page.hits[0].note == first.id,"listing order");
    const auto& row = page.hits[0];
    check(row.snippet.starts_with(u"Lists, sets and maps") && row.snippet.find(u"Iterators") != std::u16string::npos,
          "snippet skips the title");
    check(row.ribbons == 1 && row.questions == 2,"mark counts");
    check(page.total == 3 && page.trashed == 0,"totals");
    bool counted{};
    for (const auto& [book,count] : page.counts) if (book == java) counted = count == 2;
    check(counted,"notebook count");
    // A checkpoint gives the row an edited time.
    store.checkpoint(first.id);
    check(browse(path,query).hits[0].edited.size() >= 16,"edited time");
    Note longer{0,0,"four",std::string("Long\n") + std::string(4000,'x') + "\n","Long"};
    longer.notebook = java;
    longer = store.save(longer,"d");
    page = browse(path,query);
    check(page.hits.back().snippet.size() == 141 && page.hits.back().snippet.ends_with(u"…"),"snippet bound");
    // Rows are moved into the list, so a snippet must not keep a long block's buffer alive.
    check(page.hits.back().snippet.capacity() < 512,"snippet capacity bound");

    // limit pages titles beyond the default 50.
    LibraryQuery few{java};
    few.limit = 2;
    page = browse(path,few);
    check(page.hits.size() == 2 && page.more,"limit");

    // renameNote changes the title, its index and the revision; an empty name clears it.
    store.organize(second.id,{Mutation::renameNote,0,"Type safety"});
    auto renamed = store.load(second.id).value();
    check(renamed.manualTitle == "Type safety" && renamed.revision == second.revision + 1,"rename note");
    check(browse(path,{java,"safety",SearchMode::words,Scope::titles}).hits.size() == 1,"rename reindex");
    bool stale{};
    try { store.save(second,"e"); } catch (const StoreError& e) { stale = e.problem == StoreProblem::conflict; }
    check(stale,"rename makes old copies conflict");
    store.organize(second.id,{Mutation::renameNote,0,""});
    check(store.load(second.id)->manualTitle.empty(),"rename clears");

    // purge removes one note from Trash and nothing else.
    bool live{};
    try { store.purge(first.id); } catch (const StoreError&) { live = true; }
    check(live,"purge needs Trash");
    store.trash(first.id,true);
    store.trash(second.id,true);
    query.notebook = -1;
    check(browse(path,query).trashed == 2,"trashed count");
    store.purge(first.id);
    page = browse(path,{-1});
    check(page.hits.size() == 1 && page.hits[0].note == second.id && !store.load(first.id),"purge one");
}

// U4: a new notebook can start with a paper of its own, and Note info reads a note's facts.
void settingsAndInfo(const fs::path& path) {
    Store store(path);
    Appearance clean{Face::reading,Ink::automatic,false,false};
    const auto inbox = store.defaults(1);
    const auto plain = store.organize(0,{Mutation::create,0,"Copies Inbox"});
    const auto chosen = store.organize(0,{Mutation::create,0,"Clean paper",clean});
    check(store.defaults(plain) == inbox,"a new notebook copies Inbox without a choice");
    check(store.defaults(chosen) == clean,"a new notebook takes the chosen paper");
    check(noteFacts(path,0).versions == 0 && noteFacts(path,0).created.empty(),"an unsaved note has no facts");
    Note note{0,0,"facts","First\nSecond\n","First"};
    note = store.save(note,"f1");
    store.checkpoint(note.id);
    note.body = "First\nSecond, edited\n";
    note = store.save(note,"f2");
    store.checkpoint(note.id);
    const auto facts = noteFacts(path,note.id);
    const auto copy = readNote(path,note.id);
    check(copy && copy->body == note.body && copy->blocks == note.blocks && copy->revision == note.revision,"a note read without the writer");
    check(!readNote(path,0) && !readNote(path,note.id+1000),"no such note");
    store.trash(note.id,true);
    check(!readNote(path,note.id),"a note in Trash is not read");
    store.trash(note.id,false);
    check(facts.versions >= 1 && !facts.created.empty() && facts.created <= facts.edited,"note facts");
}

void noteLinks(const fs::path& path) {
    Store store(path);
    auto target = store.save(Note{0,0,"t","Trees\n","Trees"},"t1");
    const auto book = store.organize(0,{Mutation::create,0,"Java"});
    const auto value = std::to_string(target.id);
    Note a{0,0,"a","See Trees twice: Trees\n","See Trees twice: Trees"};
    a.spans = {{4,9,SpanKind::link,value},{17,22,SpanKind::link,value}};
    a = store.save(a,"a1");
    Note b{0,0,"b","Also Trees\n","Also Trees"};
    b.spans = {{5,10,SpanKind::link,value}};
    b = store.save(b,"b1");
    store.organize(b.id,{Mutation::move,book});
    // Only links count: other marks, and text that holds the same digits, do not.
    Note plain{0,0,"p",value + "\n",value};
    plain.spans = {{0,1,SpanKind::strong,{}}};
    store.save(plain,"p1");
    const auto ask = [&](NoteId id) { LibraryQuery q; q.linksOf = id; return browse(path,q); };
    auto page = ask(target.id);
    check(page.hits.size() == 2 && page.hits[0].note == b.id && page.hits[0].book == "Java" && page.hits[1].note == a.id &&
          page.hits[1].title == a.title && !page.more && page.targets.empty() && page.books.empty(),"backlinks, newest first, once a note");
    page = ask(a.id);
    check(page.targets.size() == 1 && page.targets[0].id == target.id && page.targets[0].title == "Trees" && page.hits.empty(),"targets");
    // A backup, restored into another library.
    const auto file = path/"copy.sqlite3";
    store.backup(file);
    fs::create_directories(path/"other");
    { Store other(path/"other"); }
    Store::restore(path/"other",file);
    LibraryQuery restored;
    restored.linksOf = target.id;
    check(browse(path/"other",restored).hits.size() == 2,"links survive backup and restore");
    // Renaming, moving and saving the target keeps every link.
    store.organize(target.id,{Mutation::renameNote,0,"Binary trees"});
    store.organize(target.id,{Mutation::move,book});
    check(ask(a.id).targets.at(0).title == "Binary trees" && ask(target.id).hits.size() == 2,"a rename and a move keep links");
    // A checkpoint, a change, and the restored version.
    store.checkpoint(a.id);
    const auto versions = store.revisions(a.id);
    a = store.load(a.id).value();
    a.body = "Nothing\n"; a.title = "Nothing"; a.spans.clear();
    a.blocks.clear(); a.styles.clear();
    a = store.save(a,"a2");
    check(ask(target.id).hits.size() == 1,"a removed link leaves with the save");
    a = store.restoreVersion(a.id,versions.at(0).id,"a-back");
    check(a.spans.size() == 2 && a.spans[0].value == value && ask(target.id).hits.size() == 2,"a restored version has its links");
    store.trash(b.id,true);
    check(ask(target.id).hits.size() == 1,"a note in Trash is not a backlink");
    store.trash(target.id,true);
    check(ask(a.id).targets.at(0).trashed && linkTarget(path,target.id).trashed && !linkTarget(path,target.id).gone,"target in Trash");
    store.purge(target.id);
    check(ask(a.id).targets.at(0).gone && linkTarget(path,target.id).gone && linkTarget(path,0).gone,"target gone");
    // A note that links to itself is not its own backlink.
    a.spans = {{4,9,SpanKind::link,std::to_string(a.id)}};
    a = store.save(a,"a3");
    check(ask(a.id).hits.empty() && ask(a.id).targets.size() == 1,"self link");
}

// Pin, Today and the Ribbons place (U6).
void pinsAndToday(const fs::path& path) {
    Store store(path);
    const auto book = store.organize(0,{Mutation::create,0,"Java"});
    std::vector<NoteId> ids;
    for (int i = 0; i < 8; ++i) {
        const auto name = "Note " + std::to_string(i);
        const auto saved = store.save(Note{0,0,"p" + std::to_string(i),name + "\n",name},"p" + std::to_string(i));
        store.organize(saved.id,{Mutation::move,book});
        ids.push_back(saved.id);
    }
    const auto order = [&](unsigned limit, NoteId place) {
        // Read page by page, so the cursor crosses from the pinned group to the rest.
        std::string result;
        LibraryQuery q;
        q.notebook = place;
        q.limit = limit;
        for (;;) {
            const auto page = browse(path,q);
            check(page.hits.size() <= limit,"page size");
            for (const auto& h : page.hits) result += h.title.back() + std::string(h.pinned ? "*" : "");
            if (!page.more) return result;
            check(!page.hits.empty(),"a page with more has rows");
            q.after = page.hits.back().cursor;
        }
    };
    check(order(50,book) == "01234567","no pins");
    const auto revision = store.load(ids[5]).value().revision;
    check(store.organize(ids[5],{Mutation::pin,book}) == book,"pin answers the notebook");
    store.organize(ids[2],{Mutation::pin,book});
    store.organize(ids[2],{Mutation::pin,book});
    check(store.load(ids[5]).value().revision == revision && notePinned(path,ids[5]) && !notePinned(path,ids[0]) &&
          !notePinned(path,0),"pinning keeps the revision");
    for (const unsigned limit : {1u,2u,3u,7u,8u,50u}) check(order(limit,book) == "2*5*013467","pinned first on every page size");
    check(order(50,0).find('*') == std::string::npos && order(50,0).size() == 8,"Recent keeps its order");
    // Each group is reordered by itself.
    store.organize(ids[5],{Mutation::up,book});
    store.organize(ids[0],{Mutation::up,book});
    check(order(3,book) == "5*2*013467","up stops at the top of each group");
    store.organize(ids[2],{Mutation::down,book});
    store.organize(ids[3],{Mutation::up,book});
    check(order(3,book) == "5*2*031467","down stops at the end of the pinned group");
    // Saving, a new title, Trash and a move keep a pin.
    auto note = store.load(ids[2]).value();
    note.body = "Note 2\nmore\n";
    note.blocks.clear(); note.styles.clear();
    store.save(note,"p2-again");
    store.organize(ids[2],{Mutation::renameNote,0,"Named 2"});
    check(notePinned(path,ids[2]),"a save and a rename keep the pin");
    store.trash(ids[2],true);
    check(order(3,book) == "5*031467","a pinned note leaves for Trash");
    bool refused = false;
    try { store.organize(ids[2],{Mutation::unpin,book}); } catch (const StoreError&) { refused = true; }
    check(refused,"a note in Trash is not pinned or unpinned");
    store.trash(ids[2],false);
    check(notePinned(path,ids[2]),"restored with its pin");
    store.organize(ids[2],{Mutation::unpin,book});
    store.organize(ids[5],{Mutation::unpin,book});
    check(order(3,book).find('*') == std::string::npos,"unpinned");
    LibraryQuery detailed;
    detailed.details = detailed.counts = true;
    store.organize(ids[4],{Mutation::pin,book});
    auto page = browse(path,detailed);
    check(std::ranges::count_if(page.hits,[](const Hit& h) { return h.pinned; }) == 1 && page.marked == 0,
          "Recent rows know their pin");
    // Ribbons: only live notes with a ribbon, newest first; questions do not count.
    const auto annotate = [&](NoteId id, bool question, const char* batch) {
        auto value = store.load(id).value();
        Annotation mark;
        mark.at = 0;
        mark.question = question;
        mark.label = "Mark";
        value.annotations = {mark};
        store.save(value,batch);
    };
    annotate(ids[1],false,"m1");
    annotate(ids[3],true,"m3");
    annotate(ids[6],false,"m6");
    LibraryQuery ribbons;
    ribbons.ribbons = ribbons.counts = true;
    page = browse(path,ribbons);
    check(page.hits.size() == 2 && page.hits[0].note == ids[6] && page.hits[1].note == ids[1] && page.marked == 2 &&
          page.total == 8,"notes with ribbons");
    store.trash(ids[6],true);
    page = browse(path,ribbons);
    check(page.hits.size() == 1 && page.marked == 1,"a ribbon in Trash is not listed");
    // Today: the named notebook, a chosen one, and the note with the title.
    check(!findToday(path,0,"Journal","Sat 19 Dec 2026").notebook,"no Journal yet");
    const auto journal = store.organize(0,{Mutation::create,0,"journal"});
    auto today = findToday(path,0,"Journal","Sat 19 Dec 2026");
    check(today.notebook == journal && !today.note,"found by name, without a note");
    Note dated{0,0,"d","\n",""};
    dated.manualTitle = "Sat 19 Dec 2026";
    dated = store.save(dated,"d1");
    check(!findToday(path,0,"Journal",dated.manualTitle).note,"a note elsewhere is not today's");
    store.organize(dated.id,{Mutation::move,journal});
    check(findToday(path,0,"Journal",dated.manualTitle).note == dated.id,"today's note");
    check(findToday(path,book,"Journal",dated.manualTitle).notebook == book && findToday(path,1,"x","y").notebook == 1 &&
          findToday(path,9999,"Journal",dated.manualTitle).note == dated.id,"a chosen notebook, or the named one when it is gone");
    store.trash(dated.id,true);
    check(!findToday(path,0,"Journal",dated.manualTitle).note,"a note in Trash is not opened");
}

void sortInbox(const fs::path& path) {
    Store store(path);
    const auto java = store.organize(0,{Mutation::create,0,"Java"}), biology = store.organize(0,{Mutation::create,0,"Biology"});
    int batch{};
    const auto add = [&](const std::string& body, NoteId book) {
        const auto name = "s" + std::to_string(++batch);
        const auto saved = store.save(Note{0,0,name,body,body.substr(0,body.find('\n'))},name);
        if (book != 1) store.organize(saved.id,{Mutation::move,book});
        return saved.id;
    };
    const auto suggest = [&](NoteId note) {
        LibraryQuery q;
        q.suggestFor = note;
        const auto page = browse(path,q);
        check(page.hits.empty(),"a suggestion lists no notes");
        return page.suggested;
    };
    add("Generics\nWildcards and type parameters\n",java);
    add("Streams\nLambdas filter and reduce\n",java);
    const auto cell = add("Cells\nThe nucleus holds the genome\n",biology);
    const auto first = add("Wildcards\nHow do type parameters work?\n",1);
    const auto second = add("Quiz\nNUCLEUS on Monday\n",1);
    const auto third = add("Bread\nmilk \"AND\" OR NOT NEAR(\n",1);
    // The queue is Inbox in its order, pins first.
    auto queue = inboxQueue(path);
    check(queue.notes.size() == 3 && queue.notes[0].note == first && queue.notes[2].title == "Bread" && queue.books.size() == 3,
          "the queue");
    store.organize(third,{Mutation::pin,1});
    check(inboxQueue(path).notes[0].note == third,"a pinned note is first");
    store.organize(third,{Mutation::unpin,1});
    // Suggestions: similar words, any case; nothing alike, a word every note has, Inbox and Trash say nothing.
    check(suggest(first) == java && suggest(second) == biology && suggest(third) == 0,"suggested notebooks");
    store.trash(cell,true);
    check(suggest(second) == 0,"a note in Trash suggests nothing");
    store.trash(cell,false);
    for (int i = 0; i < 210; ++i) add("Log\nmonday\n",java);
    check(suggest(second) == biology,"a word found everywhere is not rare");
    check(suggest(987654) == 0,"no such note");
    // The card leaves out the line its title came from, unless the note has a name of its own.
    auto card = inboxCard(path,first);
    check(card.found && !card.pinned && !card.more && card.title == "Wildcards" && card.text == u"How do type parameters work?","the card");
    store.organize(first,{Mutation::renameNote,0,"Named"});
    card = inboxCard(path,first);
    check(card.title == "Named" && card.text == u"Wildcards\nHow do type parameters work?","a named card");
    const auto large = add("Large\n" + std::string(30000,'x') + "\n",1);
    card = inboxCard(path,large);
    check(card.more && card.text.size() == 20000,"a long note is cut");
    store.trash(large,true);
    check(!inboxCard(path,large).found,"a note in Trash has no card");
    // The notes of a session: in the order asked for, without those in Trash, filled with the latest.
    auto live = liveNotes(path,{second,large,cell,987654,second},8,false);
    check(live.size() == 2 && live[0].note == second && live[0].title == "Quiz" && live[0].notebook == 1 && live[1].note == cell &&
          live[1].book == "Biology","live notes in order");
    check(liveNotes(path,{second,cell},1,false).size() == 1 && liveNotes(path,{large},8,false).empty(),"a limit, and only Trash");
    live = liveNotes(path,{cell},8,true);
    check(live.size() == 8 && live[0].note == cell && std::ranges::count(live,cell,&Hit::note) == 1 &&
          std::ranges::count(live,large,&Hit::note) == 0,"filled with the latest notes");
    // Undoing a move returns the note to its place, whatever moved since.
    queue = inboxQueue(path);
    const auto revision = store.load(first).value().revision;
    store.organize(first,{Mutation::move,java});
    check(!inboxCard(path,first).found && inboxQueue(path).notes[0].note == second,"a filed note leaves the queue");
    LibraryChange back{Mutation::move,1};
    back.position = queue.notes[0].position;
    store.organize(first,back);
    check(inboxQueue(path).notes[0].note == first && inboxQueue(path).notes[0].position == queue.notes[0].position &&
          store.load(first).value().revision == revision,"undo returns the note to its place");
    store.trash(first,true);
    bool refused = false;
    try { store.organize(first,back); } catch (const StoreError&) { refused = true; }
    check(refused,"a note in Trash is not moved back");
}

// U7: what organize gives back undoes a move and a removed notebook.
void undoOrganize(const fs::path& path) {
    Store store(path);
    Appearance look;
    look.ruled = true;
    const auto java = store.organize(0,{Mutation::create,0,"Java",look});
    const auto travel = store.organize(0,{Mutation::create,0,"Travel"});
    std::vector<NoteId> ids;
    for (int i = 0; i < 4; ++i) {
        const auto name = "note " + std::to_string(i);
        ids.push_back(store.save(Note{0,0,name,name,name},name).id);
        store.organize(ids.back(),{Mutation::move,java});
    }
    store.organize(ids[2],{Mutation::pin,java});
    const auto order = [&](NoteId book) {
        std::vector<NoteId> found;
        for (const auto& hit : browse(path,{book}).hits) found.push_back(hit.note);
        return found;
    };
    const auto before = order(java);

    std::optional<LibraryChange> back;
    store.organize(ids[1],{Mutation::move,travel},&back);
    check(back && back->kind == Mutation::move && back->notebook == java && order(travel) == std::vector{ids[1]},"move gives its undo");
    store.organize(ids[1],LibraryChange{*back});
    check(order(java) == before,"undone move keeps the order");
    store.organize(ids[1],{Mutation::up,java},&back);
    check(!back,"a reorder has no undo");
    store.organize(ids[1],{Mutation::down,java});

    store.trash(ids[3],true);
    const auto live = order(java);
    const auto books = [&] { return browse(path,{}).books; };
    const auto shelf = books();
    store.organize(0,{Mutation::remove,java},&back);
    check(books().size() == shelf.size()-1 && order(1).size() == 3,"removed to Inbox");
    check(store.organize(0,*back) == java,"the notebook has its id again");
    check(order(java) == live && order(1).empty(),"its notes are back in order");
    check(books().at(1).title == "Java" && books().at(1).defaults == look,"and its name, place and paper");
    store.trash(ids[3],false);
    check(store.load(ids[3])->notebook == java,"a note that was in Trash belongs to it too");
    store.trash(ids[3],true);

    store.organize(0,{Mutation::discard,java},&back);
    check(browse(path,{-1}).hits.size() == 4,"discarded to Trash");
    // Since then: one note deleted forever, one restored and moved away, and the id taken.
    store.purge(ids[0]);
    store.trash(ids[1],false);
    store.organize(ids[1],{Mutation::move,travel});
    const auto other = store.organize(0,{Mutation::create,0,"Other"});
    const auto again = store.organize(0,*back);
    check(again != other && books().size() == 4,"a new notebook keeps its id");
    check(order(again) == std::vector{ids[2]} && order(travel) == std::vector{ids[1]},"later changes stay");
    check(browse(path,{-1}).hits.size() == 1 && !store.load(ids[3]),"a note trashed before stays in Trash");
}

int main() {
    const auto path = fs::temp_directory_path()/("paperly-library-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        navigation(path);
        paging(path/"pages");
        listing(path/"listing");
        settingsAndInfo(path/"settings");
        noteLinks(path/"links");
        pinsAndToday(path/"pins");
        sortInbox(path/"sort");
        undoOrganize(path/"undo");
        fs::remove_all(path);
        std::cout << "Library navigation, annotations, search, paging, notebook paper, note facts and undo passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << " at " << path << '\n';
        return 1;
    }
}
