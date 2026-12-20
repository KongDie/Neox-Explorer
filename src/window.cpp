#include "channel.hpp"
#include <commctrl.h>
#include <algorithm>
#include <map>
#include <vector>
#include <stdexcept>
#include <sstream>
#include <iomanip>
extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
using std::string;
using std::wstring;
constexpr wchar_t ClassName[]=L"XMoonB.NeoxExplorer.Window";
constexpr COLORREF bg=RGB(19,24,34),surface=RGB(29,37,51),ink=RGB(225,233,242),
                   muted=RGB(158,180,201),accent=RGB(98,223,191);
enum Control { Filter=101, Refresh, Tree, Inspect, Modules, Back, Next, Properties,
               ModuleList, Log, Clear, Command, Submit, Api, Toggle, Hint, Title, Count,
               Current, LogTitle, LogFilter, FilterLogs };
wstring wide(const string& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);
    wstring result(n,0);
    if(n) MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),result.data(),n);
    return result;
}
string utf8(HWND control) {
    wstring text(GetWindowTextLengthW(control)+1,0);
    int size=GetWindowTextW(control,text.data(),int(text.size()));
    int n=WideCharToMultiByte(CP_UTF8,0,text.data(),size,nullptr,0,nullptr,nullptr);
    string result(n,0);
    if(n) WideCharToMultiByte(CP_UTF8,0,text.data(),size,result.data(),n,nullptr,nullptr);
    return result;
}
string quote(const string& value) {
    std::ostringstream out;
    out<<std::quoted(value);
    return out.str();
}
struct Window {
    Channel& ch;
    HINSTANCE instance=reinterpret_cast<HINSTANCE>(&__ImageBase);
    HWND hwnd=nullptr,previous=nullptr;
    HWND controls[FilterLogs+1]{};
    HBRUSH base=CreateSolidBrush(bg),panel=CreateSolidBrush(surface);
    HFONT body=nullptr,heading=nullptr,mono=nullptr;
    bool modules=false,keyHeld=false,updating=false,pinned=false;
    int dpi=96;
    std::map<string,HTREEITEM> nodes;
    std::vector<Record> fields,plugins;
    std::deque<wstring> logs;
    string selected,path;
    bool dirty=false;
    explicit Window(Channel& channel):ch(channel){}
    ~Window(){
        if(hwnd && IsWindow(hwnd)) DestroyWindow(hwnd);
        UnregisterClassW(ClassName,instance);
        for(auto f:{body,heading,mono}) if(f) DeleteObject(f);
        DeleteObject(base);DeleteObject(panel);
    }
    int px(int n) const {return MulDiv(n,dpi,96);}
    HFONT font(int size,const wchar_t* face,int weight=FW_NORMAL){
        return CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                           CLEARTYPE_QUALITY,0,face);
    }
    HWND make(int id,const wchar_t* type,const wchar_t* caption,DWORD style,HFONT f=nullptr){
        HWND w=CreateWindowExW(0,type,caption,WS_CHILD|WS_VISIBLE|style,0,0,1,1,hwnd,
                               reinterpret_cast<HMENU>(INT_PTR(id)),instance,nullptr);
        if(!w) throw std::runtime_error("control creation failed");
        SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(f?f:body),FALSE);
        controls[id]=w;
        return w;
    }
    void label(int id,const wchar_t* caption,HFONT f=nullptr) {
        make(id,L"STATIC",caption,SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,f);
    }
    void button(int id,const wchar_t* caption){
        make(id,L"BUTTON",caption,BS_OWNERDRAW|WS_TABSTOP);
    }
    void input(int id,const wchar_t* cue){
        HWND edit=make(id,L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP|WS_BORDER);
        SendMessageW(edit,EM_SETLIMITTEXT,2048,0);
        SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(cue));
        SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(7),px(7)));
    }
    void table(int id,std::initializer_list<const wchar_t*> labels){
        auto list=make(id,WC_LISTVIEWW,L"",LVS_REPORT|LVS_SHOWSELALWAYS|LVS_SINGLESEL|WS_TABSTOP);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(list,surface);ListView_SetTextBkColor(list,surface);ListView_SetTextColor(list,ink);
        int index=0;
        for(auto text:labels){
            LVCOLUMNW col{};
            col.mask=LVCF_TEXT|LVCF_WIDTH;
            col.pszText=const_cast<wchar_t*>(text);
            col.cx=px(150);
            ListView_InsertColumn(list,index++,&col);
        }
    }
    void create(){
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_TREEVIEW_CLASSES|ICC_LISTVIEW_CLASSES};
        if(!InitCommonControlsEx(&cc)) throw std::runtime_error("common controls");
        WNDCLASSW wc{};
        wc.hInstance=instance;wc.lpfnWndProc=dispatch;wc.lpszClassName=ClassName;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=base;
        if(!RegisterClassW(&wc)) throw std::runtime_error("window class");
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        HDC dc=GetDC(nullptr);
        dpi=GetDeviceCaps(dc,LOGPIXELSY);
        ReleaseDC(nullptr,dc);
        const int width=std::min(px(1080),int(work.right-work.left)-16);
        const int height=std::min(px(740),int(work.bottom-work.top)-16);
        hwnd=CreateWindowExW(WS_EX_APPWINDOW,ClassName,L"NeoX Explorer",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
            (work.left+work.right-width)/2,(work.top+work.bottom-height)/2,width,height,nullptr,nullptr,instance,this);
        if(!hwnd) throw std::runtime_error("CreateWindow");
        body=font(15,L"Microsoft YaHei UI");
        heading=font(21,L"Segoe UI",FW_SEMIBOLD);
        mono=font(15,L"Consolas");
        label(Title,L"NeoX Explorer",heading);
        label(Count,L"等待宿主数据");
        label(Hint,L"F7  显示 / 隐藏     Ctrl+L  命令栏");
        input(Filter,L"搜索对象，按 Enter");
        button(Refresh,L"刷新");
        auto tree=make(Tree,WC_TREEVIEWW,L"",TVS_HASBUTTONS|TVS_HASLINES|TVS_LINESATROOT|TVS_SHOWSELALWAYS|WS_TABSTOP);
        TreeView_SetBkColor(tree,surface);TreeView_SetTextColor(tree,ink);
        TreeView_SetItemHeight(tree,px(27));
        button(Inspect,L"检查器");button(Modules,L"插件");button(Back,L"后退");
        button(Next,L"前进");button(Api,L"接口");button(Toggle,L"切换下次启动");
        label(Current,L"选择左侧对象查看属性");
        table(Properties,{L"成员",L"类型",L"值 / 方法签名",L"权限"});
        table(ModuleList,{L"插件 ID",L"版本",L"状态",L"下次启动"});
        label(LogTitle,L"运行日志");
        input(LogFilter,L"筛选来源或内容");button(FilterLogs,L"筛选");button(Clear,L"清空");
        auto output=make(Log,L"EDIT",L"",ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL|WS_TABSTOP,mono);
        SendMessageW(output,EM_SETLIMITTEXT,1048576,0);
        input(Command,L"输入命令，例如 inspect neox 或 plugins");
        button(Submit,L"执行");
        page(false);
        layout();
    }
    void page(bool showModules) {
        modules=showModules;
        for(int id:{Properties,Api,Next,Back}) ShowWindow(controls[id],modules?SW_HIDE:SW_SHOW);
        for(int id:{ModuleList,Toggle}) ShowWindow(controls[id],modules?SW_SHOW:SW_HIDE);
        if(modules) {
            SetWindowTextW(controls[Current],L"选择插件后可切换下次启动状态");
            ch.send("plugins.refresh");
        } else {
            SetWindowTextW(controls[Current],L"选择对象，双击可写属性或方法以填入命令");
            if(!selected.empty()) ch.send("inspector.refresh");
        }
        InvalidateRect(controls[Inspect],nullptr,FALSE);
        InvalidateRect(controls[Modules],nullptr,FALSE);
    }
    void layout(){
        if(!controls[Submit]) return;
        RECT r{};GetClientRect(hwnd,&r);
        int w=MulDiv(r.right,96,dpi),h=MulDiv(r.bottom,96,dpi);
        int left=std::clamp(w/3,225,355),x=left+25,rw=w-x-15,y=h-std::clamp(h/3,175,260);
        auto place=[&](int id,int a,int b,int width,int height){
            MoveWindow(controls[id],px(a),px(b),px(std::max(1,width)),px(std::max(1,height)),TRUE);
        };
        place(Title,15,5,165,36);place(Count,184,6,w-465,35);place(Hint,w-274,6,264,35);
        place(Filter,15,48,left-70,30);place(Refresh,left-48,48,63,30);
        place(Tree,15,87,left,y-94);
        place(Inspect,x,48,85,30);place(Modules,x+90,48,75,30);
        place(Back,w-209,48,61,30);place(Next,w-144,48,61,30);place(Api,w-79,48,64,30);
        place(Toggle,w-154,48,139,30);place(Current,x,84,rw,29);
        for(int id:{Properties,ModuleList}){
            place(id,x,116,rw,y-123);
            int first=rw/4;
            ListView_SetColumnWidth(controls[id],0,px(first));
            ListView_SetColumnWidth(controls[id],1,px(86));
            ListView_SetColumnWidth(controls[id],2,px(std::max(80,rw-first-206)));
            ListView_SetColumnWidth(controls[id],3,px(93));
        }
        place(LogTitle,15,y,150,30);place(LogFilter,w-378,y,220,28);
        place(FilterLogs,w-151,y,64,28);place(Clear,w-81,y,66,28);
        place(Log,15,y+35,w-30,h-y-95);
        place(Command,15,h-48,w-119,33);place(Submit,w-97,h-48,82,33);
    }
    static bool local(HWND target) {
        DWORD pid=0;
        return target && GetWindowThreadProcessId(target,&pid) && pid==GetCurrentProcessId();
    }
    void toggle(){
        if(IsWindowVisible(hwnd) && !IsIconic(hwnd)){
            ShowWindow(hwnd,SW_HIDE);
            if(local(previous)) SetForegroundWindow(previous);
            ch.send("@hidden");
        } else {
            auto front=GetForegroundWindow();
            if(local(front) && front!=hwnd) previous=front;
            ShowWindow(hwnd,SW_RESTORE);
            SetForegroundWindow(hwnd);
            ch.send("@shown");
            ch.send("tree.refresh "+utf8(controls[Filter]));
            if(modules) ch.send("plugins.refresh");
            else if(!selected.empty()) ch.send("inspector.refresh");
            dirty=true;
        }
    }
    void submit(int id){
        auto text=utf8(controls[id]);
        if(id==Filter) ch.send("tree.refresh "+text);
        else if(id==LogFilter) ch.send("logs "+text);
        else if(!text.empty()){
            if(text=="help") {
                addLine(L"objects  ·  search  ·  inspect  ·  edit  ·  invoke  ·  gameapi  ·  plugins  ·  logs  ·  history");
            } else ch.send(text);
            SetWindowTextW(controls[Command],L"");
        }
    }
    void addLine(wstring text){
        if(logs.size()>=2000) logs.pop_front();
        logs.push_back(text.substr(0,4096));
        dirty=true;
    }
    void showLogs(){
        if(!dirty || !IsWindowVisible(hwnd)) return;
        dirty=false;
        wstring all;
        size_t i=logs.size(),size=0;
        while(i && size<500000) size+=logs[--i].size()+2;
        all.reserve(size);
        for(;i<logs.size();++i) {all+=logs[i];all+=L"\r\n";}
        auto edit=controls[Log];
        DWORD first=0,last=0;
        SendMessageW(edit,EM_GETSEL,(WPARAM)&first,(LPARAM)&last);
        SetWindowTextW(edit,all.c_str());
        if(first!=last) SendMessageW(edit,EM_SETSEL,first,last);
        else {SendMessageW(edit,EM_SETSEL,all.size(),all.size());SendMessageW(edit,EM_SCROLLCARET,0,0);}
    }
    void row(int id,std::initializer_list<string> values){
        HWND list=controls[id];
        int index=ListView_GetItemCount(list),col=0;
        for(auto& value:values){
            wstring w=wide(value);
            LVITEMW item{};item.iItem=index;item.iSubItem=col++;item.mask=LVIF_TEXT;item.pszText=w.data();
            if(item.iSubItem==0) ListView_InsertItem(list,&item);
            else ListView_SetItem(list,&item);
        }
    }
    void receive(const Record& r){
        auto& op=r.verb;
        if(r.owner=="ui" && op=="toggle") toggle();
        if(r.owner=="tools.explorer"){
            HWND tree=controls[Tree];
            if(op=="begin"){
                updating=true;nodes.clear();
                SendMessageW(tree,WM_SETREDRAW,FALSE,0);TreeView_DeleteAllItems(tree);
            } else if(op=="row"){
                auto parent=nodes.find(r.b);
                auto text=wide((parent==nodes.end()?r.c:r.c.substr(r.c.rfind('/')+1))+"   ·   "+r.d);
                TVINSERTSTRUCTW item{};
                item.hParent=parent==nodes.end()?TVI_ROOT:parent->second;
                item.hInsertAfter=TVI_LAST;
                item.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_STATE;
                item.item.pszText=text.data();item.item.lParam=_strtoui64(r.a.c_str(),nullptr,10);
                item.item.stateMask=TVIS_EXPANDED;item.item.state=TVIS_EXPANDED;
                nodes[r.a]=TreeView_InsertItem(tree,&item);
            } else if(op=="end"){
                updating=false;SendMessageW(tree,WM_SETREDRAW,TRUE,0);InvalidateRect(tree,nullptr,TRUE);
                SetWindowTextW(controls[Count],(std::to_wstring(nodes.size())+L" 个对象").c_str());
                auto pos=nodes.find(selected.empty()?"":selected.substr(1));
                if(pos!=nodes.end()) TreeView_SelectItem(tree,pos->second);
                else if(!nodes.empty()) TreeView_SelectItem(tree,TreeView_GetRoot(tree));
            }
        }
        if(r.owner=="tools.inspector"){
            if(op=="begin"){
                selected=r.a;path=selected.empty()?"":r.b;
                fields.clear();ListView_DeleteAllItems(controls[Properties]);
                if(!modules) SetWindowTextW(controls[Current],wide(r.b+"    "+r.c+"    "+r.a).c_str());
            } else if(op=="row"){
                fields.push_back(r);
                row(Properties,{r.b,r.c,r.d,r.a=="read"?"只读":r.a=="edit"?"可编辑":"调用"});
            } else if(op=="end"){
                EnableWindow(controls[Back],r.a=="1");EnableWindow(controls[Next],r.b=="1");
            } else if(op=="focus" && r.a.size()>1){
                auto node=nodes.find(r.a.substr(1));
                if(node!=nodes.end()){
                    updating=true;TreeView_SelectItem(controls[Tree],node->second);updating=false;
                }
            }
        }
        if(r.owner=="tools.plugins"){
            if(op=="begin") {plugins.clear(); ListView_DeleteAllItems(controls[ModuleList]);}
            if(op=="row"){plugins.push_back(r);row(ModuleList,{r.a,r.b,r.c,r.d=="1"?"禁用":"启用"});}
        }
        if(r.owner=="tools.log"){
            if(op=="begin") {logs.clear();dirty=true;}
            if(op=="row") addLine(wide(r.a+"   ["+r.b+"] "+r.c));
            if(op=="expire" && !logs.empty()) {logs.pop_front();dirty=true;}
        }
        if(r.owner=="tools.console" && op=="clear"){logs.clear();dirty=true;}
    }
    void prefill(){
        int i=ListView_GetNextItem(controls[Properties],-1,LVNI_SELECTED);
        if(i<0 || size_t(i)>=fields.size()) return;
        auto& r=fields[i];
        if(r.a=="read") return;
        string cmd=(r.a=="edit"?"edit ":"invoke ")+selected+" "+quote(r.b)+" ";
        if(r.a=="edit"){
            auto value=r.d;
            if(r.c=="Vec3") std::replace(value.begin(),value.end(),',',' ');
            cmd+=r.c=="string"?quote(value):value;
        }
        SetWindowTextW(controls[Command],wide(cmd).c_str());SetFocus(controls[Command]);
        SendMessageW(controls[Command],EM_SETSEL,-1,-1);
    }
    void action(int id){
        switch(id){
        case Refresh: submit(Filter);break;
        case Inspect: page(false);break;
        case Modules: page(true);break;
        case Back: ch.send("back");break;
        case Next: ch.send("forward");break;
        case Api: ch.send(path.empty()?"gameapi":"gameapi "+path);break;
        case Clear: ch.send("logs.clear");break;
        case FilterLogs: submit(LogFilter);break;
        case Submit: submit(Command);break;
        case Toggle: {
            int n=ListView_GetNextItem(controls[ModuleList],-1,LVNI_SELECTED);
            if(n>=0 && size_t(n)<plugins.size()) ch.send("plugins.toggle "+plugins[n].a);
            break;
        }
        }
    }
    LRESULT message(UINT msg,WPARAM w,LPARAM l) {
        switch(msg){
        case WM_CLOSE: if(IsWindowVisible(hwnd)){if(IsIconic(hwnd)) ShowWindow(hwnd,SW_HIDE);else toggle();} return 0;
        case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={px(745),px(520)};return 0;
        case WM_SIZE: if(w!=SIZE_MINIMIZED) layout();return 0;
        case WM_COMMAND:
            if(HIWORD(w)==BN_CLICKED) action(LOWORD(w));
            return 0;
        case WM_NOTIFY: {
            auto h=reinterpret_cast<NMHDR*>(l);
            if(!updating && h->idFrom==Tree && h->code==TVN_SELCHANGEDW){
                auto id=reinterpret_cast<NMTREEVIEWW*>(l)->itemNew.lParam;
                if(modules) page(false);
                ch.send("select #"+std::to_string(id));
            }
            if(h->idFrom==Properties && h->code==NM_DBLCLK) prefill();
            break;
        }
        case WM_DRAWITEM:{
            auto d=reinterpret_cast<DRAWITEMSTRUCT*>(l);
            if(d->CtlType!=ODT_BUTTON) break;
            bool active=d->CtlID==Submit || d->CtlID==unsigned(modules?Modules:Inspect);
            COLORREF fill=(d->itemState&ODS_SELECTED)?RGB(68,135,133):active?accent:RGB(44,56,74);
            SetDCBrushColor(d->hDC,fill);FillRect(d->hDC,&d->rcItem,(HBRUSH)GetStockObject(DC_BRUSH));
            SetTextColor(d->hDC,(d->itemState&ODS_DISABLED)?muted:active?bg:ink);
            SetBkMode(d->hDC,TRANSPARENT);
            wchar_t title[64]{};GetWindowTextW(d->hwndItem,title,64);
            DrawTextW(d->hDC,title,-1,&d->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            return TRUE;
        }
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:{
            auto dc=reinterpret_cast<HDC>(w);
            auto id=GetDlgCtrlID(reinterpret_cast<HWND>(l));
            bool edit=msg==WM_CTLCOLOREDIT || id==Log;
            SetBkColor(dc,edit?surface:bg);
            SetTextColor(dc,id==Title?accent:((id==Count||id==Hint)?muted:ink));
            return reinterpret_cast<LRESULT>(edit?panel:base);
        }
        }
        return DefWindowProcW(hwnd,msg,w,l);
    }
    static LRESULT CALLBACK dispatch(HWND w,UINT msg,WPARAM a,LPARAM b) noexcept {
        auto self=reinterpret_cast<Window*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);
            self->hwnd=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self) return DefWindowProcW(w,msg,a,b);
        try{return self->message(msg,a,b);}catch(...){return 0;}
    }
    void loop(){
        ch.running=true;ch.send("@ready");
        while(!ch.quit){
            MSG msg{};
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                if(msg.message==WM_QUIT) return;
                if(msg.message==WM_KEYDOWN){
                    if(msg.wParam==VK_F7) {
                        if(!keyHeld && !(msg.lParam&(1<<30))) toggle();
                        keyHeld=true;
                        continue;
                    }
                    if(msg.wParam=='L' && (GetKeyState(VK_CONTROL)&0x8000)){SetFocus(controls[Command]);continue;}
                    if(msg.wParam==VK_RETURN){
                        int id=GetDlgCtrlID(msg.hwnd);
                        if(id==Command || id==Filter || id==LogFilter){submit(id);continue;}
                    }
                }
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
            bool foreground=local(GetForegroundWindow());
            bool down=foreground && (GetAsyncKeyState(VK_F7)&0x8000);
            if(down && !keyHeld) toggle();
            keyHeld=down;
            if(pinned!=foreground && IsWindowVisible(hwnd)){
                pinned=foreground;
                SetWindowPos(hwnd,pinned?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,
                             SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            }
            for(auto& record:ch.drain()) receive(record);
            showLogs();
            MsgWaitForMultipleObjectsEx(0,nullptr,16,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        }
    }
};
}

void runWindow(Channel& channel) noexcept {
    try {
        Window ui(channel);
        ui.create();
        ui.loop();
    } catch(const std::exception& e) {
        channel.send(string("@error window startup: ")+e.what());
    } catch(...) {channel.send("@error native UI failed");}
    channel.running=false;
}
