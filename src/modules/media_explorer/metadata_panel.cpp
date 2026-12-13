#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#endif
#include "metadata_panel.hpp"
#include "columns.hpp"
#include "files.hpp"
#include "preview_io.hpp"
#include "rows.hpp"
#include "search_tags.hpp"
#include <numeric>
#include <cmath>
#include <cwctype>

namespace media::right_sidebar {
namespace {
constexpr int pad=7,coverSize=130;
#ifdef _WIN32
constexpr auto pathSeparators=L"\\/";
#else
constexpr auto pathSeparators=L"/";
#endif
enum Column { fileName=0,fileSize,modified,format,title,artist,album,date,genre,comment,
    description,bpm,key,tags,favorite,mark,rate,channels,offsetColumn,duration,bits,peak,track,loudness,image,
    filePath=-1 };
constexpr int priority[]={title,format,channels,bits,duration,artist,album,filePath};
constexpr const wchar_t* labels[]={
    L"File name",L"File size",L"Modified",L"Format",L"Title",L"Artist",L"Album",L"Date",
    L"Genre",L"Comment",L"Description",L"BPM",L"Key",L"Custom tags",L"Favorite",
    L"Temporary mark",L"Sample rate",L"Channels",L"Start offset",L"Length",L"Bit depth",
    L"Peak volume",L"Track number",L"Loudness",L"Image"
};
std::wstring columnName(HWND list,int col){
    if(col<int(std::size(labels)))return labels[col];
#ifdef _WIN32
    wchar_t name[512]{};
    LVCOLUMNW item{};
    item.mask=LVCF_TEXT;item.pszText=name;item.cchTextMax=512;
    ListView_GetColumn(list,col,&item);
    return name;
#else
    char name[1024]{};
    LVCOLUMN item{};
    item.mask=LVCF_TEXT;item.pszText=name;item.cchTextMax=1024;
    ListView_GetColumn(list,col,&item);
    return audition::decode(name);
#endif
}
std::wstring valueAt(HWND list,int row,int col){
#ifdef _WIN32
    wchar_t buf[8192]{};
    ListView_GetItemText(list,row,col,buf,int(std::size(buf)));
    std::wstring s(buf);
#else
    char buf[16384]{};
    ListView_GetItemText(list,row,col,buf,int(std::size(buf)));
    auto s=audition::decode(buf);
#endif
    auto first=s.find_first_not_of(L" \r\n\t");
    if(first==s.npos)return {};
    s=s.substr(first,s.find_last_not_of(L" \r\n\t")-first+1);
    for(auto& ch:s)if(ch==L'\n' || ch==L'\r' || ch==L'\t')ch=L' ';
    return s;
}
void text(HDC dc,const std::wstring& value,RECT& rect,int flags){
    flags|=DT_SINGLELINE|DT_NOPREFIX;
#ifdef _WIN32
    DrawTextW(dc,value.c_str(),int(value.size()),&rect,flags);
#else
    DrawText(dc,silence::utf8(value).c_str(),-1,&rect,flags);
#endif
}
// Use the same palette as the shortcut tree. Keep secondary labels
// legible even on low-contrast themes and mid-gray SWELL backgrounds.
int labelColor(int bg,int fg){
    auto luminance=[](int color){
        auto linear=[](int channel){
            double c=channel/255.;
            return c<=.04045?c/12.92:std::pow((c+.055)/1.055,2.4);
        };
        return .2126*linear(GetRValue(color))+.7152*linear(GetGValue(color))+
               .0722*linear(GetBValue(color))+.05;
    };
    double base=luminance(bg);
    for(int weight=68;weight<100;weight+=4){
        auto mix=[&](int a,int b){return (a*(100-weight)+b*weight)/100;};
        int color=RGB(mix(GetRValue(bg),GetRValue(fg)),mix(GetGValue(bg),GetGValue(fg)),
                      mix(GetBValue(bg),GetBValue(fg)));
        double ratio=luminance(color)/base;
        if(ratio>=4.5 || ratio<=1/4.5)return color;
    }
    return fg;
}
int current(HWND list){
    if(!ListView_GetSelectedCount(list))return -1;
    auto row=ListView_GetNextItem(list,-1,LVNI_FOCUSED);
    if(row>=0 && (ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED))return row;
    return ListView_GetNextItem(list,-1,LVNI_SELECTED);
}
}

void MetadataPanel::read(HWND list,int row,const std::wstring& file){
    std::vector<Field> next;
    if(row>=0 && (!file.empty() || valueAt(list,row,format).find(L'<')!=0)){
        int count=Header_GetItemCount(ListView_GetHeader(list));
        std::vector<int> order(std::clamp(count,0,512));
        std::iota(order.begin(),order.end(),0);
        if(count>0 && count<=512)ListView_GetColumnOrderArray(list,count,order.data());
        auto append=[&](int col){
            if(col==mark)return; // Temporary preview state, not file metadata.
            if(col==filePath){
                auto end=file.find_last_of(pathSeparators);
                if(end==file.npos)return;
                bool root=end==0;
#ifdef _WIN32
                root=root || (end==2 && file[1]==L':');
#endif
                next.push_back({col,L"Pathname",file.substr(0,root?end+1:end)});
                return;
            }
            if(col<0 || col>=count || extensionAt(col) || ListView_GetColumnWidth(list,col)<=0)return;
            auto v=valueAt(list,row,col);
            if(v.empty())return;
            auto label=columnName(list,col);
            if(label.empty())return;
            if(col==bits && v.find_first_of(L"kK")!=v.npos)label=L"Bitrate";
            if(col==fileName)v=v.substr(v.find_last_of(pathSeparators)+1);
            next.push_back({col,std::move(label),std::move(v)});
        };
        for(int col:priority)append(col);
        for(int col:order)
            if(std::find(std::begin(priority),std::end(priority),col)==std::end(priority))append(col);
    }
    if(fields!=next || selected!=row || path!=file){
        if(path!=file || selected!=row)offset=0;
        scan={};notice.clear();
        selected=row;path=file;
        fields=std::move(next);
        pressed=hover=-1;
        reflow=true;
        covers::metadata(path);
    }
}

void MetadataPanel::hide(){
    covers::metadata({});
    *this=MetadataPanel{};
}
void MetadataPanel::resize(HWND panel){
    size(panel);
    reflow=true;
    InvalidateRect(panel,nullptr,FALSE);
}
void MetadataPanel::update(HWND panel,HWND list,requiem::RowResolver& rows){
    auto now=std::chrono::steady_clock::now();
    int row=current(list);
    if((invalid && scan.field>=0) || (scan.field<0 && !notice.empty() && now>=noticeUntil)){
        scan={};notice.clear();reflow=true;
    }
    if(invalid || row!=selected || now>=check){
        invalid=false;
        check=now+std::chrono::milliseconds(600);
        rows.refresh();
        auto file=row>=0?rows.path(row):std::wstring{};
        read(list,row,file);
    }
    if(scan.field>=0)advance(panel,list);
    auto cover=path.empty()?nullptr:covers::find(path);
    if(picture!=cover){
        picture=std::move(cover);
        reflow=true;
    }
    POINT mouse{};
    GetCursorPos(&mouse);
    ScreenToClient(panel,&mouse);
    int hot=hit(mouse.x,mouse.y);
    if(reflow || hot!=hover){
        hover=hot;
        InvalidateRect(panel,nullptr,FALSE);
    }
}

// Keep measured lines for hit testing. Wrapping never changes the value
// submitted to Media Explorer, even on paths without any spaces.
void MetadataPanel::layout(HWND panel,HDC dc){
    lines.clear();
    RECT sample{};
    text(dc,L"Ag",sample,DT_CALCRECT);
    lineHeight=std::max(14,int(sample.bottom-sample.top)+2);
    int y=pad+(picture?coverSize+pad:0);
    int available=std::max(1,width-2*pad);
    for(int i=0;i<int(fields.size());++i){
        auto& field=fields[i];
        lines.push_back({-1,y,available,field.label});
        y+=lineHeight;
        auto& v=field.value;
        for(size_t start=0;start<v.size();){
            auto measure=[&](size_t end){
                RECT r{};
                text(dc,v.substr(start,end-start),r,DT_CALCRECT);
                return int(r.right-r.left);
            };
            size_t end=std::min(v.size(),start+size_t(available));
            if(measure(end)>available){
                size_t lo=start+1,hi=end;
                while(lo<hi){
                    auto mid=lo+(hi-lo+1)/2;
                    if(measure(mid)<=available)lo=mid;else hi=mid-1;
                }
                end=lo;
            }
            if(end<v.size()){
                auto split=v.find_last_of(L" \\/",end-1);
                if(split!=v.npos && split>=start+(end-start)/2)end=split+1;
#ifdef _WIN32
                if(IS_HIGH_SURROGATE(v[end-1]))end=end==start+1?end+1:end-1;
#endif
            }
            lines.push_back({i,y,measure(end),v.substr(start,end-start)});
            y+=lineHeight;
            start=v.find_first_not_of(L' ',end);
        }
        y+=pad;
    }
    if(fields.empty())lines.push_back({-2,pad,available,L"Select a file to view metadata."});
    reflow=false;
    extent(panel,y);
}
void MetadataPanel::paint(HWND panel,HDC dc,int bg,int fg){
#ifdef _WIN32
    auto font=SendMessage(GetDlgItem(GetParent(panel),1015),WM_GETFONT,0,0);
    auto old=SelectObject(dc,font?HFONT(font):GetStockObject(DEFAULT_GUI_FONT));
#endif
    if(reflow)layout(panel,dc);
    if(picture && offset<pad+coverSize){
        RECT box{pad,pad-offset,pad+coverSize,pad+coverSize-offset};
        auto dest=covers::fit(box,picture->w,picture->h);
        covers::paint(dc,*picture,dest);
    }
    int label=labelColor(bg,fg);
#ifdef _WIN32
    int hoverBg=GetSysColor(COLOR_HIGHLIGHT),hoverText=GetSysColor(COLOR_HIGHLIGHTTEXT);
#else
    int hoverBg=fg,hoverText=bg;
#endif
    SetBkMode(dc,TRANSPARENT);
    for(auto& line:lines){
        int y=line.top-offset;
        if(y+lineHeight<=0)continue;
        if(y>height)break;
        RECT area{pad,y,width-pad,y+lineHeight};
        bool hot=line.field>=0 && line.field==hover;
        if(hot){
            RECT highlight{pad-1,y,std::min(width-pad,pad+line.width+1),y+lineHeight};
            auto brush=CreateSolidBrush(hoverBg);
            FillRect(dc,&highlight,brush);
            DeleteObject(brush);
        }
        SetTextColor(dc,line.field==-1?label:hot?hoverText:fg);
        text(dc,line.text,area,DT_VCENTER|DT_END_ELLIPSIS);
    }
    if(!notice.empty()){
        RECT message{1,1,width+1,lineHeight+pad};
        auto brush=CreateSolidBrush(bg);
        FillRect(dc,&message,brush);
        DeleteObject(brush);
        message.left=pad;
        SetTextColor(dc,fg);
        text(dc,notice,message,DT_VCENTER|DT_END_ELLIPSIS);
    }
#ifdef _WIN32
    if(old)SelectObject(dc,old);
#endif
}
int MetadataPanel::hit(int x,int y) const {
    if(!notice.empty() && y<=lineHeight+pad)return -1;
    if(reflow || x<pad || x>width-pad || y<header || y>height)return -1;
    for(auto& line:lines){
        if(line.top>y+offset)break;
        if(line.field>=0 && y+offset<line.top+lineHeight && x<pad+line.width)return line.field;
    }
    return -1;
}
void MetadataPanel::submit(HWND owner,int index,const std::wstring& expression){
    const auto& f=fields[index];
    int col=f.column;
    bool nativeText=col>=title && col<=tags;
    int searchField=nativeText?42024+col:col>image?42189:42027;
    notice.clear();
    if(expression.empty() || !search_tags::filterMetadata(owner,searchField,searchField==42027 && col!=format,
        f.label+L": "+f.value,expression))notice=L"Filter too long for REAPER";
    noticeUntil=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    reflow=true;
}

void MetadataPanel::click(HWND owner,int index){
    if(index<0 || index>=int(fields.size()))return;
    scan={};
    const auto& field=fields[index];
    auto col=field.column;
    auto v=field.value;
    if(col==filePath){
        // Keep the final separator in the filter to exclude sibling prefixes.
        auto end=path.find_last_of(pathSeparators);
        if(end!=path.npos)search_tags::filterFolder(owner,path.substr(0,end+1));
        return;
    }
    if(col==format)v=L"."+v+L"$";
    else if(col==fileName){
        if(!path.empty())v=path.substr(path.find_last_of(pathSeparators)+1);
        v+=L"$";
    }else if(((col>=title && col<=tags) || col>image) && v.find(L'"')==v.npos){
        v=L"^"+v+L"$";
    }else{
        // Reading virtual cells must stay on the host thread. Only do this
        // on demand, with a time budget and cancellation on list changes.
        scan.field=index;
        scan.count=ListView_GetItemCount(GetDlgItem(owner,1001));
        notice=L"Filtering...";
        reflow=true;
        return;
    }
    submit(owner,index,L"\""+v+L"\"");
}

void MetadataPanel::advance(HWND panel,HWND list){
    if(scan.count!=ListView_GetItemCount(list)){
        scan={};notice.clear();reflow=true;
        return;
    }
    auto stop=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);
    const auto& f=fields[scan.field];
    while(scan.row<scan.count){
        int row=scan.row++;
        auto type=valueAt(list,row,format);
        auto name=[&]{
            auto file=valueAt(list,row,fileName);
            auto ext=L"."+type;
            if(file.size()>=ext.size()){
                auto suffix=file.substr(file.size()-ext.size());
                if(std::equal(suffix.begin(),suffix.end(),ext.begin(),
                    [](wchar_t a,wchar_t b){return towlower(a)==towlower(b);}))return file;
            }
            return file+ext;
        };
        if(scan.checking)scan.matches.check(type,name());
        else if(!scan.matches.add(type,valueAt(list,row,f.column)==f.value,name)){
            int index=scan.field;
            scan={};
            submit(GetParent(panel),index,{});
            return;
        }
        if(std::chrono::steady_clock::now()>=stop)return;
    }
    if(!scan.checking && scan.matches.needsCheck()){
        scan.checking=true;scan.row=0;
        return;
    }
    auto completed=std::move(scan);
    scan={};
    submit(GetParent(panel),completed.field,completed.matches.expression());
}
}
