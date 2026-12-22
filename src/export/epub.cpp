#include "book.h"
#include <zip.h>
#include <algorithm>
#include <array>
#include <ctime>
#include <map>

namespace paperly::publishing {
namespace {
std::string xml(std::string_view value) {
    std::string out;
    for(unsigned char c:value) {
        require(c>=32 || c=='\t' || c=='\n');
        switch(c) {
        case '&': out+="&amp;"; break;
        case '<': out+="&lt;"; break;
        case '>': out+="&gt;"; break;
        case '"': out+="&quot;"; break;
        case 39: out+="&apos;"; break;
        default: out+=static_cast<char>(c);
        }
    }
    return out;
}
std::string inlineText(const Block& block) {
    if(block.spans.empty()) return xml(block.text);
    // Flatten intersecting editor spans into well-nested XHTML runs.
    std::map<int,std::array<int,4>> changes;
    for(const auto& span:block.spans) {
        ++changes[span.start][static_cast<int>(span.kind)];
        --changes[span.end][static_cast<int>(span.kind)];
    }
    std::array<int,4> active{};
    std::string out;
    int first=0;
    std::size_t link=0;     // Links are in order and never overlap.
    for(const auto& [end,delta]:changes) {
        while(link<block.spans.size() && (block.spans[link].kind!=SpanKind::link || block.spans[link].end<=first)) ++link;
        const int chapter=active[3] && link<block.chapters.size()?block.chapters[link]:0;
        // A note outside this book has no place to lead to.
        if(chapter) out+="<a href=\"c"+std::to_string(chapter)+"p1.xhtml#c"+std::to_string(chapter)+"\">";
        else if(active[3]) out+="<u>";
        if(active[0]) out+="<em>";
        if(active[1]) out+="<strong>";
        if(active[2]) out+="<mark>";
        out+=xml(std::string_view(block.text).substr(first,end-first));
        if(active[2]) out+="</mark>";
        if(active[1]) out+="</strong>";
        if(active[0]) out+="</em>";
        if(chapter) out+="</a>";
        else if(active[3]) out+="</u>";
        for(int i=0;i<4;++i) active[i]+=delta[i];
        first=end;
    }
    return out+xml(std::string_view(block.text).substr(first));
}

struct Package {
    zip_t* archive{zip_open("result",ZIP_CREATE|ZIP_EXCL,nullptr)};
    int entries{};
    std::uintmax_t used{fs::file_size("job.db")};
    ~Package(){if(archive) zip_discard(archive);}
    void add(const std::string& name,const std::string& data,bool store=false) {
        require(archive && ++entries<=60000);
        used+=data.size()+256;
        require(used*2<quota);
        const auto path="entry"+std::to_string(entries);
        std::ofstream file;
        file.exceptions(std::ios::badbit|std::ios::failbit);
        file.open(path,std::ios::binary);
        file<<data;
        file.close();
        auto source=zip_source_file(archive,path.c_str(),0,-1);
        require(source!=nullptr);
        auto n=zip_file_add(archive,name.c_str(),source,ZIP_FL_ENC_UTF_8);
        if(n<0) zip_source_free(source);
        require(n>=0 && zip_set_file_compression(archive,n,store?ZIP_CM_STORE:ZIP_CM_DEFLATE,0)==0);
    }
};
constexpr auto css=R"(body{margin:4%;line-height:1.5;overflow-wrap:anywhere}
h1,h2,h3{line-height:1.25;break-after:avoid} h1{font-size:1.6em}h2{font-size:1.35em}h3{font-size:1.15em}
p,li,aside,blockquote{white-space:pre-wrap;margin-block:.4em}
aside,blockquote{margin-inline:1em;border-inline-start:.15em solid;padding-inline-start:.7em}
pre,code{font-family:monospace;white-space:pre-wrap;overflow-wrap:anywhere;word-break:break-all;tab-size:4}
ul{padding-inline-start:1.4em}li.task{list-style-type:none}.a1{text-align:center}.a2{text-align:end}.a3{text-align:justify}
@media(max-width:30em){body{margin:2%}ul{padding-inline-start:1em}blockquote{margin-inline:.5em}})";
}

void render(Book& book) {
    Package pkg;
    pkg.add("mimetype","application/epub+zip",true);
    pkg.add("META-INF/container.xml",R"(<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="book.opf" media-type="application/oebps-package+xml"/></rootfiles></container>)");
    const auto& s=book.settings;
    const auto lang=xml(s.locale);
    const std::string start="<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" lang=\""+
        lang+"\" xml:lang=\""+lang+"\"><head><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/><title>";
    std::string manifest=R"(<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/><item id="css" href="style.css" media-type="text/css"/>)";
    std::string style=css,spine;
    if(s.handwriting) {
        std::ifstream file(resources()/"fonts/Kalam-Regular.ttf",std::ios::binary);
        require(file.good());
        pkg.add("Kalam.ttf",std::string(std::istreambuf_iterator<char>(file),{}));
        std::ifstream license(resources()/"fonts/kalam.txt");
        require(license.good());
        pkg.add("OFL.txt",std::string(std::istreambuf_iterator<char>(license),{}));
        manifest+=R"(<item id="font" href="Kalam.ttf" media-type="font/ttf"/><item id="license" href="OFL.txt" media-type="text/plain" fallback="nav"/>)";
        style+="@font-face{font-family:Kalam;src:url(Kalam.ttf)}body{font-family:Kalam,serif}";
    }
    pkg.add("style.css",style);
    auto nav=start+xml(s.title)+"</title></head><body><nav epub:type=\"toc\"><h1 dir=\"auto\">"+xml(s.title)+"</h1><ol>";
    for(const auto& chapter:book.chapters) {
        const auto id="c"+std::to_string(chapter.number);
        auto title=xml(chapter.title);
        if(title.empty()) title="Untitled";
        nav+="<li><a dir=\"auto\" href=\""+id+"p1.xhtml#"+id+"\">"+title+"</a></li>";
        const auto head=start+title+"</title></head><body>";
        std::string body;
        bool first=true;
        int part=0,depth=0;
        auto close=[&](int level){
            while(depth>level){body+="</li></ul>"; --depth;}
        };
        auto flush=[&]{
            close(0);
            auto key=id+"p"+std::to_string(++part);
            manifest+="<item id=\""+key+"\" href=\""+key+".xhtml\" media-type=\"application/xhtml+xml\"/>";
            spine+="<itemref idref=\""+key+"\"/>";
            pkg.add(key+".xhtml",head+body+"</body></html>");
            body.clear();
        };
        book.chapterBlocks(chapter,chapter.title,[&](const Block& b){
            if(body.size()>=256*1024) flush();
            auto content=inlineText(b);
            std::string attributes=" dir=\"auto\" class=\"a"+std::to_string(static_cast<int>(b.style.alignment))+
                (b.style.role==Role::task?" task\"":"\"");
            if(first) {
                attributes+=" id=\""+id+"\"";
                first=false;
            }
            if(nests(b.style.role)) {
                // U+2611 and U+2610: a ticked and an empty box.
                if(b.style.role==Role::task) content=(b.style.done?"\xE2\x98\x91 ":"\xE2\x98\x90 ")+content;
                int level=b.style.depth+1;
                close(level);
                if(depth==level) body+="</li><li"+attributes+">";
                while(depth<level) {body+="<ul><li"+attributes+">"; ++depth;}
                body+=content;
                return;
            }
            close(0);
            constexpr const char* tags[]={"p","h1","h2","h3","li","blockquote","pre"};
            const std::string tag=b.question?"aside":tags[static_cast<int>(b.style.role)];
            if(b.question) content="Question "+std::to_string(b.number)+". "+content;
            if(b.style.role==Role::code) content="<code>"+content+"</code>";
            if(content.empty()) content="<br/>";
            body+="<"+tag+attributes+">"+content+"</"+tag+">";
        });
        flush();
    }
    pkg.add("nav.xhtml",nav+"</ol></nav></body></html>");
    char timestamp[32]{};
    auto now=std::time(nullptr);
    std::strftime(timestamp,sizeof(timestamp),"%Y-%m-%dT%H:%M:%SZ",std::gmtime(&now));
    pkg.add("book.opf",R"(<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="uid"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="uid">urn:uuid:)"+
        xml(s.id)+"</dc:identifier><dc:title>"+xml(s.title)+"</dc:title><dc:language>"+lang+"</dc:language>"+
        (s.author.empty()?"":"<dc:creator>"+xml(s.author)+"</dc:creator>")+"<meta property=\"dcterms:modified\">"+
        timestamp+"</meta></metadata><manifest>"+manifest+"</manifest><spine>"+spine+"</spine></package>");
    zip_register_cancel_callback_with_state(pkg.archive,[](zip_t*,void*)->int{
        std::error_code ec;
        return fs::exists("cancel",ec)?1:0;
    },nullptr,nullptr);
    require(zip_close(pkg.archive)==0);
    pkg.archive=nullptr;
    auto check=zip_open("result",ZIP_RDONLY|ZIP_CHECKCONS,nullptr);
    require(check && zip_get_num_entries(check,0)==pkg.entries);
    zip_discard(check);
    std::ifstream file("result",std::ios::binary);
    char header[58]{};
    file.read(header,sizeof(header));
    require(file && header[8]==0 && header[9]==0 && header[28]==0 && header[29]==0 &&
            std::string_view(header+30,28)=="mimetypeapplication/epub+zip");
}
}
