#include "book.h"
#include <windows.h>
#include <cairo-pdf.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>
#include <algorithm>
#include <bit>
#include <cmath>

namespace paperly::publishing {
namespace {
constexpr double mm=72.0/25.4, side=18*mm, top=20*mm;
constexpr double box=9;     // A task's box, in points.
constexpr int perPage=24;
using Layout=std::unique_ptr<PangoLayout,decltype(&g_object_unref)>;
struct Pages {
    Book& book;
    const Options& s;
    cairo_surface_t* surface;
    cairo_t* cr;
    PangoContext* context;
    double width,height,y=top;
    int page{},chapter{};
    bool drawing{},warned{};
    explicit Pages(Book& b):book(b),s(book.settings),width(s.letter?612:210*mm),height(s.letter?792:297*mm) {
        // No host font discovery. Restrict embedding to the packaged OFL families.
        auto config=FcConfigCreate();
        require(config!=nullptr);
        for(const auto& f:fs::directory_iterator(resources()/"fonts")) if(f.path().extension()==".ttf") {
            auto path=path8(f.path());
            require(FcConfigAppFontAddFile(config,reinterpret_cast<const FcChar8*>(path.c_str()))!=0);
        }
        FcConfigSetCurrent(config);
        auto map=pango_cairo_font_map_new_for_font_type(CAIRO_FONT_TYPE_FT);
        require(map!=nullptr);
        pango_fc_font_map_set_config(PANGO_FC_FONT_MAP(map),config);
        FcConfigDestroy(config);
        context=pango_font_map_create_context(map);
        g_object_unref(map);
        pango_cairo_context_set_resolution(context,72);
        pango_context_set_round_glyph_positions(context,FALSE);
        surface=cairo_pdf_surface_create("result",width,height);
        cr=cairo_create(surface);
        cairo_pdf_surface_set_metadata(surface,CAIRO_PDF_METADATA_TITLE,s.title.c_str());
        if(!s.author.empty()) cairo_pdf_surface_set_metadata(surface,CAIRO_PDF_METADATA_AUTHOR,s.author.c_str());
    }
    ~Pages() {
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        g_object_unref(context);
    }
    void ink() {
        if(s.dark) cairo_set_source_rgb(cr,.93,.94,.96);
        else cairo_set_source_rgb(cr,.11,.15,.21);
    }
    Layout layout(const std::string& text,double size,double available,bool bold=false,bool code=false,int number=0) {
        Layout p(pango_layout_new(context),g_object_unref);
        auto font=pango_font_description_new();
        pango_font_description_set_family(font,code?"Noto Sans Mono":s.handwriting?"Kalam":"Noto Sans");
        pango_font_description_set_size(font,static_cast<int>(size*PANGO_SCALE));
        if(bold) pango_font_description_set_weight(font,PANGO_WEIGHT_BOLD);
        pango_layout_set_font_description(p.get(),font);
        pango_font_description_free(font);
        pango_layout_set_width(p.get(),static_cast<int>(available*PANGO_SCALE));
        pango_layout_set_wrap(p.get(),PANGO_WRAP_WORD_CHAR);
        pango_layout_set_text(p.get(),text.data(),static_cast<int>(text.size()));
        if(!warned && pango_layout_get_unknown_glyphs_count(p.get())) {
            std::ofstream("warning")<<chapter<<" "<<number;
            warned=true;
        }
        return p;
    }
    void label(const std::string& str,double x,double at,double size,double space,bool bold=false) {
        auto p=layout(str,size,space,bold);
        pango_layout_set_ellipsize(p.get(),PANGO_ELLIPSIZE_END);
        pango_layout_set_height(p.get(),-1);
        cairo_move_to(cr,x,at);
        pango_cairo_show_layout(cr,p.get());
    }
    void next() {
        book.check(chapter);
        if(drawing && page) cairo_show_page(cr);
        ++page;
        y=top;
        if(!drawing) return;
        if(s.dark) cairo_set_source_rgb(cr,.09,.12,.17);
        else cairo_set_source_rgb(cr,1,1,1);
        cairo_paint(cr);
        ink();
        label(s.title,side,23,9,width-side*2);
        label(std::to_string(page),width-side-36,height-36,9,36);
    }
    // Drawn, because the packaged fonts have no matching pair of box characters.
    void tick(double x,double at,bool done) {
        cairo_save(cr);
        cairo_set_line_width(cr,.8);
        cairo_rectangle(cr,x,at,box,box);
        cairo_stroke(cr);
        if(done) {
            cairo_set_line_width(cr,1.3);
            cairo_move_to(cr,x+2,at+box*.52);
            cairo_line_to(cr,x+box*.42,at+box-2.2);
            cairo_line_to(cr,x+box-1.8,at+2.2);
            cairo_stroke(cr);
        }
        cairo_restore(cr);
    }
    void paragraph(const Block& b) {
        const auto role=b.style.role;
        const bool code=role==Role::code, list=role==Role::list, task=role==Role::task;
        const bool heading=role>=Role::title && role<=Role::heading3;
        const double size=code?10:role==Role::title?21:role==Role::heading2?17:role==Role::heading3?14:11.5;
        const auto prefix=list?std::string("•  "):b.question?"Question "+std::to_string(b.number)+". ":"";
        const double inset=list?b.style.depth*17:task?b.style.depth*17+box+6:role==Role::quote?18:0;
        const auto room=width-side*2-2*inset;
        auto p=layout(prefix+b.text,size,room,heading,code,b.number);
        auto l=p.get();
        if(code || list) pango_layout_set_indent(l,-14*PANGO_SCALE);
        if(code) {
            auto tabs=pango_tab_array_new(1,FALSE);
            pango_tab_array_set_tab(tabs,0,PANGO_TAB_LEFT,24*PANGO_SCALE);
            pango_layout_set_tabs(l,tabs);
            pango_tab_array_free(tabs);
        }
        if(b.style.alignment==Alignment::center) pango_layout_set_alignment(l,PANGO_ALIGN_CENTER);
        if(b.style.alignment==Alignment::end) pango_layout_set_alignment(l,PANGO_ALIGN_RIGHT);
        if(b.style.alignment==Alignment::justify) pango_layout_set_justify(l,TRUE);
        auto attrs=pango_attr_list_new();
        if(code) pango_attr_list_insert(attrs,pango_attr_insert_hyphens_new(FALSE));
        for(const auto& span:b.spans) {
            PangoAttribute* a{};
            if(span.kind==SpanKind::strong) a=pango_attr_weight_new(PANGO_WEIGHT_BOLD);
            if(span.kind==SpanKind::emphasis) a=pango_attr_style_new(PANGO_STYLE_ITALIC);
            if(span.kind==SpanKind::highlight) a=s.dark?pango_attr_background_new(29000,21000,2000):
                                                       pango_attr_background_new(65535,61000,37000);
            if(span.kind==SpanKind::link) a=pango_attr_underline_new(PANGO_UNDERLINE_SINGLE);
            if(!a) continue;
            a->start_index=static_cast<guint>(prefix.size()+span.start);
            a->end_index=static_cast<guint>(prefix.size()+span.end);
            pango_attr_list_insert(attrs,a);
        }
        pango_layout_set_attributes(l,attrs);
        pango_attr_list_unref(attrs);
        const int lines=pango_layout_get_line_count(l);
        auto it=pango_layout_get_iter(l);
        for(int index=0;index<lines;++index) {
            PangoRectangle rect{};
            pango_layout_iter_get_line_extents(it,nullptr,&rect);
            const double line=rect.height/double(PANGO_SCALE)+2;
            const auto base=(pango_layout_iter_get_baseline(it)-rect.y)/double(PANGO_SCALE);
            double keep=line;
            if(lines>=4 && (!index || index==lines-2)) keep+=line;
            if(heading && index==lines-1) keep+=48;
            if(y>top && y+keep>height-top) next();
            if(drawing) {
                if(s.ruled && !heading && !code) {
                    cairo_set_source_rgba(cr,.38,.55,.75,.4);
                    cairo_set_line_width(cr,.45);
                    cairo_move_to(cr,side,y+line-1);
                    cairo_line_to(cr,width-side,y+line-1);
                    cairo_stroke(cr);
                    ink();
                }
                const double left=side+inset+rect.x/double(PANGO_SCALE);
                const auto run=pango_layout_iter_get_line_readonly(it);
                if(task && !index) {
                    const bool rtl=run->resolved_dir==PANGO_DIRECTION_RTL;
                    tick(rtl?left+rect.width/double(PANGO_SCALE)+6:left-box-6,y+base-box+1,b.style.done);
                }
                cairo_move_to(cr,left,y+base);
                pango_cairo_show_layout_line(cr,run);
                for(std::size_t i=0;i<b.chapters.size();++i) {
                    if(b.spans[i].kind!=SpanKind::link || !b.chapters[i]) continue;
                    const int from=std::max(static_cast<int>(prefix.size())+b.spans[i].start,run->start_index);
                    const int to=std::min(static_cast<int>(prefix.size())+b.spans[i].end,run->start_index+run->length);
                    if(from>=to) continue;
                    int* ranges{};
                    int count{};
                    pango_layout_line_get_x_ranges(run,from,to,&ranges,&count);
                    for(int k=0;k<count;++k) {
                        // In whole thousandths: Cairo reads numbers in the C locale.
                        const auto number=[](double value){
                            const auto n=std::llround(value*1000);
                            const auto part=std::to_string(n%1000);
                            return std::to_string(n/1000)+"."+std::string(3-part.size(),'0')+part;
                        };
                        const double x=side+inset+ranges[2*k]/double(PANGO_SCALE);
                        const double wide=(ranges[2*k+1]-ranges[2*k])/double(PANGO_SCALE);
                        const auto place="dest='chapter"+std::to_string(b.chapters[i])+"' rect=["+number(x)+" "+number(y)+" "+
                            number(wide)+" "+number(line)+"]";
                        cairo_tag_begin(cr,CAIRO_TAG_LINK,place.c_str());
                        cairo_tag_end(cr,CAIRO_TAG_LINK);
                    }
                    g_free(ranges);
                }
            }
            y+=line;
            pango_layout_iter_next_line(it);
        }
        pango_layout_iter_free(it);
        y+=code?0:heading?8:4;
    }
    void chapters(std::ostream* index=nullptr) {
        for(const auto& c:book.chapters) {
            chapter=c.number;
            next();
            if(index) *index<<page<<'\n';
            if(drawing) {
                const auto name="chapter"+std::to_string(chapter);
                cairo_tag_begin(cr,CAIRO_TAG_DEST,("name='"+name+"' x=0 y=0").c_str());
                cairo_tag_end(cr,CAIRO_TAG_DEST);
                cairo_pdf_surface_add_outline(surface,CAIRO_PDF_OUTLINE_ROOT,c.title.c_str(),
                    ("dest='"+name+"'").c_str(),CAIRO_PDF_OUTLINE_FLAG_OPEN);
            }
            book.chapterBlocks(c,s.notebook?c.title:s.title,[&](const Block& b){paragraph(b);});
        }
    }
    void run() {
        if(s.notebook) {
            page=(static_cast<int>(book.chapters.size())+perPage-1)/perPage;
            std::ofstream index("pages");
            chapters(&index);
            index.close();
            require(index.good());
            chapter=page=0;
            drawing=true;
            std::ifstream offsets("pages");
            for(const auto& c:book.chapters) {
                if((c.number-1)%perPage==0) {
                    next();
                    label("Contents",side,y,22,width-2*side,true);
                    label(s.author,side,y+36,11,width-2*side);
                    y+=67;
                }
                int target{};
                require(static_cast<bool>(offsets>>target));
                auto dest="dest='chapter"+std::to_string(c.number)+"'";
                cairo_tag_begin(cr,CAIRO_TAG_LINK,dest.c_str());
                label(c.title,side,y,11,width-2*side-55);
                label(std::to_string(target),width-side-44,y,11,44);
                cairo_tag_end(cr,CAIRO_TAG_LINK);
                y+=24;
            }
        }
        drawing=true;
        chapters();
        cairo_show_page(cr);
        cairo_surface_finish(surface);
        require(cairo_status(cr)==CAIRO_STATUS_SUCCESS && cairo_surface_status(surface)==CAIRO_STATUS_SUCCESS);
    }
};
}

// PDFium is used only by the PDF child. Reopen the finished bytes on each page request.
void preview(int page) {
    auto module=LoadLibraryExW((resources()/"pdfium.dll").c_str(),nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    require(module!=nullptr);
    auto symbol=[&](const char* name){
        auto addr=GetProcAddress(module,name);
        require(addr!=nullptr);
        return addr;
    };
    using Ptr=void*;
    std::bit_cast<void(*)()>(symbol("FPDF_InitLibrary"))();
    auto doc=std::bit_cast<Ptr(*)(const char*,const char*)>(symbol("FPDF_LoadDocument"))("result",nullptr);
    require(doc!=nullptr);
    int count=std::bit_cast<int(*)(Ptr)>(symbol("FPDF_GetPageCount"))(doc);
    require(page<count);
    auto handle=std::bit_cast<Ptr(*)(Ptr,int)>(symbol("FPDF_LoadPage"))(doc,page);
    require(handle!=nullptr);
    constexpr int width=1050;
    const auto w=std::bit_cast<double(*)(Ptr)>(symbol("FPDF_GetPageWidth"))(handle);
    const auto h=std::bit_cast<double(*)(Ptr)>(symbol("FPDF_GetPageHeight"))(handle);
    require(w>500 && w<700 && h>700 && h<900);
    const int height=static_cast<int>(std::round(h*width/w));
    std::vector<unsigned char> pixels(width*height*4,255);
    auto bmp=std::bit_cast<Ptr(*)(int,int,int,Ptr,int)>(symbol("FPDFBitmap_CreateEx"))(
        width,height,4,pixels.data(),width*4);
    require(bmp!=nullptr);
    std::bit_cast<void(*)(Ptr,Ptr,int,int,int,int,int,int)>(symbol("FPDF_RenderPageBitmap"))(
        bmp,handle,0,0,width,height,0,1);
    std::ofstream out("page",std::ios::binary);
    out.write(reinterpret_cast<char*>(&count),4);
    out.write(reinterpret_cast<const char*>(&height),4);
    out.write(reinterpret_cast<char*>(pixels.data()),static_cast<std::streamsize>(pixels.size()));
    out.close();
    require(out.good());
    std::bit_cast<void(*)(Ptr)>(symbol("FPDFBitmap_Destroy"))(bmp);
    std::bit_cast<void(*)(Ptr)>(symbol("FPDF_ClosePage"))(handle);
    std::bit_cast<void(*)(Ptr)>(symbol("FPDF_CloseDocument"))(doc);
    std::bit_cast<void(*)()>(symbol("FPDF_DestroyLibrary"))();
    FreeLibrary(module);
}
void render(Book& book) {
    { Pages pages(book); pages.run(); }
    preview(0);
}
}
