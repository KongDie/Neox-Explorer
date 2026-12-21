// Include once in the original UI translation unit, before the renderer.
// Uses only Dear ImGui and the data adapter. No access to host graphics objects.
#include "nxe_tree.hpp"
#include <mutex>
#include <atomic>
#include <cstring>
#include <cmath>

static nxe::Model view;
static nxe::Tree hierarchy;
static bool g_show_ui = true;
static bool g_show_explorer = true;
static bool& g_show_inspector = view.showInspector;
static bool g_show_console = true;
static bool g_show_log = true;
static bool g_reset_layout = false;
static bool g_focus_inspector = false;
static char g_tree_filter[256]{}, g_search_query[256]{}, g_attr_filter[256]{};
static int g_root_filter = 0, g_search_scope = 0, explorer_tab = 0, inspector_tab = 0;
static std::mutex inbox_lock;
static std::vector<std::pair<int,std::string>> inbox;
static std::atomic<bool> initial_roots{false};

static void add_log(int level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(inbox_lock);
    inbox.emplace_back(level,msg);
}

// The bootstrap thread only posts an initial refresh. UI state and responses
// are always handled on the frame thread.
static void submit_py(const std::string& action, const json& payload) {
    if (action == "roots") { initial_roots.store(true); return; }
    view.post(action,payload);
}

#include "nxe_adapter.inl"

static void poll_py_results() {
    std::vector<std::pair<int,std::string>> batch;
    { std::lock_guard<std::mutex> lock(inbox_lock); batch.swap(inbox); }
    for (const auto& line : batch) view.log.append(line.first,line.second);
    if (!view.send) view.send = send_existing_request;
    if (initial_roots.exchange(false)) view.reload();
    read_existing_results();
}

namespace nxe_ui {
using std::string;
using std::to_string;
inline float larger(float x, float y) { return x > y ? x : y; }
inline float smaller(float x, float y) { return x < y ? x : y; }
inline float clamp(float v, float lo, float hi) { return larger(lo,smaller(hi,v)); }
inline ImVec4 rgb(unsigned color) {
    return ImVec4(float(color >> 16 & 255)/255, float(color >> 8 & 255)/255, float(color & 255)/255, 1);
}
inline ImU32 ink(unsigned color) { return ImGui::GetColorU32(rgb(color)); }
constexpr unsigned green = 0x356649, teal = 0x65d4c2, light = 0xe7e7e7, muted = 0x9b9fa3;
inline float avail() { return ImGui::GetContentRegionAvail().x; }
inline float step() { return ImGui::GetFrameHeightWithSpacing(); }
inline void tip(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::BeginTooltip(); ImGui::PushTextWrapPos(460);
        ImGui::TextUnformatted(text); ImGui::PopTextWrapPos(); ImGui::EndTooltip();
    }
}
inline bool button(const char* label, bool active = false, float w = 0) {
    if (active) ImGui::PushStyleColor(ImGuiCol_Button,rgb(green));
    bool result = ImGui::Button(label, ImVec2(w,0));
    if (active) ImGui::PopStyleColor();
    return result;
}
inline void tabs(int& tab, const char* first, const char* second) {
    float w = (avail()-ImGui::GetStyle().ItemSpacing.x)*0.5f;
    if (button(first,tab==0,w)) tab = 0;
    ImGui::SameLine();
    if (button(second,tab==1,-1)) tab = 1;
}
static double copiedUntil = 0;
inline void copy(const string& text) {
    ImGui::SetClipboardText(text.c_str());
    copiedUntil = ImGui::GetTime()+1.15;
}
inline void readOnly(const char* id, const string& s, ImVec2 size) {
    ImGui::InputTextMultiline(id, const_cast<char*>(s.c_str()), s.size()+1, size,
        ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
}
// Draw raw text as data. Labels containing ##, %, or duplicate names are safe.
inline void textAt(ImVec2 p, float w, const string& label, unsigned color, bool right = false) {
    if (w < 2) return;
    auto* dl = ImGui::GetWindowDrawList();
    float tw = ImGui::CalcTextSize(label.c_str()).x;
    float x = right ? p.x + larger(0,w-tw) : p.x;
    ImVec4 clip(p.x,p.y,p.x+w,p.y+ImGui::GetFontSize()+2);
    dl->AddText(nullptr,0,ImVec2(x,p.y),ink(color),label.c_str(),nullptr,0,&clip);
}
struct Rect { float x, y, w, h; };
struct Layout { Rect tree, inspector, console, log; };
static Layout layout(float width, float height) {
    float gap = width < 1400 ? 7 : 12;
    float top = step() + 14, h = larger(300, height-top-gap);
    float usable = width-4*gap;
    if (width < 900) {
        float left = larger(280,std::floor((width-3*gap)*0.43f));
        float topH = std::floor((h-gap)*.57f);
        float c = larger(338,width-left-3*gap);
        // On compact screens, share the left column with Watch.
        bool share = view.console.watch.visible;
        float treeH = share ? larger(185,std::floor((h-2*gap)*.35f)) : topH;
        return {{gap,top,left,treeH},{left+2*gap,top,c,topH},
                {left+2*gap,top+topH+gap,c,h-topH-gap},
                {gap,top+treeH+gap,left,share?treeH:h-topH-gap}};
    }
    float right = clamp(usable*0.218f,280,460);
    float left = clamp(usable*0.276f,236,smaller(540,usable-340-right));
    float center = larger(340,usable-left-right);
    float hi = std::floor((h-gap)*0.585f);
    float middle = left+gap*2;
    return {{gap,top,left,h},{middle,top,center,hi},
            {middle,top+hi+gap,center,h-hi-gap},
            {width-gap-right,top,right,smaller(h,larger(335,h*0.55f))}};
}
static Layout panels;
static bool panel(const char* title, bool& show, Rect rect, float minWidth, float minHeight=185) {
    // A panel may have been hidden during a display change or column split.
    static std::unordered_map<string,Rect> defaults;
    auto& last=defaults[title];
    bool reset=g_reset_layout || last.x!=rect.x || last.y!=rect.y || last.w!=rect.w || last.h!=rect.h;
    last=rect;
    const auto cond = reset ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
    ImGui::SetNextWindowPos({rect.x,rect.y},cond);
    ImGui::SetNextWindowSize({rect.w,rect.h},cond);
    ImGui::SetNextWindowSizeConstraints({minWidth,minHeight},ImGui::GetIO().DisplaySize);
    if (!ImGui::Begin(title,nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoSavedSettings)) return false;
    auto p = ImGui::GetWindowPos();
    float width = ImGui::GetWindowWidth(), height = ImGui::GetFrameHeight();
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({p.x+1,p.y+1},{p.x+width-1,p.y+height+6},ink(0x101010));
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(title);
    ImGui::SameLine(width-32);
    ImGui::InvisibleButton("##hide",{26,height});
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    dl->AddRectFilled(a,b,ink(ImGui::IsItemHovered()?0x626262:0x393939));
    dl->AddLine({a.x+6,(a.y+b.y)*.5f},{b.x-6,(a.y+b.y)*.5f},ink(light),1.5f);
    if (ImGui::IsItemClicked()) show = false;
    tip("Hide panel. Click its toolbar button to restore.");
    ImGui::Spacing();
    return true;
}
static int pager(const nxe::Page& p) {
    int dest = -1;
    ImGui::BeginDisabled(!p.offset);
    if (button("<##prev")) dest = p.offset-p.size;
    ImGui::EndDisabled(); ImGui::SameLine();
    ImGui::TextDisabled("%d - %d / %d",p.total ? p.offset+1 : 0,
        (std::min)(p.offset+p.size,p.total),p.total);
    ImGui::SameLine(); ImGui::BeginDisabled(!p.more());
    if (button(">##next")) dest = p.offset+p.size;
    ImGui::EndDisabled();
    return dest;
}
static void select(nxe::Selection s) {
    g_focus_inspector = !view.showInspector;
    view.select(std::move(s));
}
} // namespace nxe_ui

static void apply_ue_style() {
    using namespace nxe_ui;
    auto& s = ImGui::GetStyle();
    s.WindowRounding = s.FrameRounding = s.TabRounding = s.GrabRounding = s.ScrollbarRounding = 0;
    s.WindowPadding = {6,5}; s.FramePadding = {7,4}; s.ItemSpacing = {4,4};
    s.CellPadding = {5,4}; s.ScrollbarSize = 13; s.GrabMinSize = 12;
    s.WindowBorderSize = 1; s.FrameBorderSize = 0; s.ChildBorderSize = 1;
    s.IndentSpacing = 16;
    auto* c = s.Colors;
    c[ImGuiCol_Text] = rgb(light); c[ImGuiCol_TextDisabled] = rgb(muted);
    c[ImGuiCol_WindowBg] = rgb(0x252525); c[ImGuiCol_ChildBg] = rgb(0x1c1c1c);
    c[ImGuiCol_PopupBg] = rgb(0x202020); c[ImGuiCol_Border] = rgb(0x090909);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = rgb(0x101010);
    c[ImGuiCol_FrameBg] = rgb(0x131313); c[ImGuiCol_FrameBgHovered] = rgb(0x282f2c);
    c[ImGuiCol_FrameBgActive] = rgb(0x1a3126); c[ImGuiCol_CheckMark] = rgb(0x9bd6a5);
    c[ImGuiCol_Button] = rgb(0x414141); c[ImGuiCol_ButtonHovered] = rgb(0x4e795c);
    c[ImGuiCol_ButtonActive] = rgb(0x295a40); c[ImGuiCol_Header] = rgb(green);
    c[ImGuiCol_HeaderHovered] = rgb(0x3b5447); c[ImGuiCol_HeaderActive] = rgb(0x477c5b);
    c[ImGuiCol_ScrollbarBg] = rgb(0x101010); c[ImGuiCol_ScrollbarGrab] = rgb(0x474747);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(0x727272); c[ImGuiCol_ScrollbarGrabActive] = rgb(green);
    c[ImGuiCol_TableHeaderBg] = rgb(0x303030); c[ImGuiCol_TableBorderLight] = rgb(0x353535);
    c[ImGuiCol_TableBorderStrong] = rgb(0x444444); c[ImGuiCol_TableRowBgAlt] = rgb(0x222222);
    c[ImGuiCol_TextSelectedBg] = rgb(0x336246); c[ImGuiCol_Separator] = rgb(0x414141);
    c[ImGuiCol_ResizeGrip] = rgb(0x434343); c[ImGuiCol_ResizeGripHovered] = rgb(green);
    c[ImGuiCol_NavCursor] = rgb(teal);
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = rgb(0x393939);
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = rgb(green);
    c[ImGuiCol_TabHovered] = rgb(0x497559);
    c[ImGuiCol_TabSelectedOverline] = c[ImGuiCol_TabDimmedSelectedOverline] = rgb(teal);
}

#include "../mcp/panel.inl"
static void draw_navbar() {
    using namespace nxe_ui;
    ImVec2 display = ImGui::GetIO().DisplaySize;
    static ImVec2 before;
    if (before.x != display.x || before.y != display.y) {
        if (display.x > 0 && display.y > 0) { before = display; g_reset_layout = true; }
    }
    ImGui::SetNextWindowPos({display.x*.5f,0},ImGuiCond_Always,{.5f,0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg,rgb(0x191919));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(display.x < 950 ? 7.f : 13.f,4));
    if (ImGui::Begin("##NXENav",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
                ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("NXE");
        ImGui::SameLine(); ImGui::TextDisabled("1.2");
        auto toggle = [](const char* label, bool& open) {
            ImGui::SameLine(); if (button(label,open)) open = !open;
        };
        toggle("Object Explorer",g_show_explorer); toggle("Inspector",g_show_inspector);
        toggle("Python Console",g_show_console); toggle("Watch",view.console.watch.visible); toggle("Log",g_show_log);
        mcpPanel();
        ImGui::SameLine();
        if (button("Reset Layout")) {
            g_reset_layout = true;
            g_show_explorer = g_show_inspector = g_show_console = g_show_log = true;
        }
        ImGui::SameLine();
        ImGui::TextColored(rgb(!g_py_ready ? 0xffcc58 : teal), "%s",
            !g_py_ready ? "Waiting" : ImGui::GetTime()<copiedUntil ? "Copied" :
            view.pending.size() == (view.syncId ? 1u : 0u) ? "Ready" : "Sync...");
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button,rgb(0x914343));
        if (button("F7 / Ins")) g_show_ui = false;
        ImGui::PopStyleColor();
    }
    ImGui::End(); ImGui::PopStyleVar(); ImGui::PopStyleColor();
    panels = layout(display.x,display.y);
}

#include "nxe_controls.inl"
namespace nxe_ui {
static void treeRow(nxe::Row& r) {
    const auto& n = r.node;
    auto& io = ImGui::GetIO();
    float h = ImGui::GetFrameHeight();
    ImGui::PushID(r.key.c_str());
    float offset = smaller(float(r.depth)*15, larger(0,avail()-180));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+offset);
    if (r.kind != nxe::Row::Object) {
        ImGui::AlignTextToFramePadding();
        if (r.kind == nxe::Row::Pager) {
            int dest = pager(view.branches.at(n.oid).page);
            if (dest >= 0) view.children(n.oid,dest,true);
        } else if (r.kind == nxe::Row::Error) {
            if (button("Retry")) view.children(n.oid,view.branches.at(n.oid).page.offset,true);
            tip(n.label.c_str()); ImGui::SameLine();
            ImGui::TextColored(rgb(0xff8c82),"Read failed");
        } else ImGui::TextDisabled("%s",n.label.c_str());
        ImGui::PopID(); return;
    }
    bool branch = !r.cycle && !n.oid.empty() && (n.expandable || r.open);
    if (branch) {
        ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
        if (ImGui::ArrowButton("##toggle",r.open?ImGuiDir_Down:ImGuiDir_Right))
            view.toggle(r.key,n.oid);
        ImGui::PopStyleColor();
        tip("Expand / collapse");
    } else {
        ImGui::Dummy({h,h}); // Reserve the arrow column for leaf rows.
    }
    ImGui::SameLine(0,1);
    if (n.canHide && !n.oid.empty()) {
        bool value = n.visible;
        if (ImGui::Checkbox("##visible",&value)) {
            submit_py("set",{{"oid",n.oid},{"op","visible"},{"val",value}});
            auto sync = [&](std::vector<nxe::Node>& nodes){
                for (auto& a : nodes) if (a.oid == n.oid) a.visible = value;
            };
            sync(view.roots); for (auto& b : view.branches) sync(b.second.rows);
            view.dirty = true;
        }
        ImGui::SameLine();
    }
    bool selected = view.selected.valid() && (view.selected.key.empty() ?
            view.selected.oid == n.oid : view.selected.key == r.key);
    float w = larger(avail(),12);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##object", selected,ImGuiSelectableFlags_AllowDoubleClick,{w,h-ImGui::GetStyle().FramePadding.y})) {
        bool dbl = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (dbl && branch) view.toggle(r.key,n.oid);
        else if (!n.oid.empty()) select({n.oid,n.label,r.path,r.key});
        else if (dbl) copy(n.value.empty()?n.label:n.value);
        else if (!n.value.empty()) select({"",n.type,r.path,r.key,0,n.value});
    }
    if (ImGui::IsItemHovered() && !io.MouseDown[0]) tip(r.path.c_str());
    auto b = view.branches.find(n.oid);
    string size;
    if (r.cycle) size = "ref";
    else if (b!=view.branches.end() && b->second.pending) size = "...";
    else if (b!=view.branches.end() && !b->second.error.empty()) size = "!";
    else if (!r.open && n.count >= 0 && b!=view.branches.end()) size = to_string(n.count);
    else if (b!=view.branches.end() && b->second.loaded) size = to_string(b->second.page.total);
    else if (n.count > 0 || n.collection) size = to_string(n.count);
    pos.y += (h-ImGui::GetFontSize())*.5f;
    float slot = size.empty()?0:ImGui::CalcTextSize(size.c_str()).x+13;
    textAt({pos.x+3,pos.y},w-6-slot,n.label,n.canHide && !n.visible ? muted : light);
    textAt(pos,w-7,size,selected?light:muted,true);
    if (ImGui::BeginPopupContextItem("NodeMenu")) {
        if (!n.oid.empty() && ImGui::MenuItem("Inspect")) select({n.oid,n.label,r.path,r.key});
        if (!r.cycle && !n.oid.empty() && ImGui::MenuItem("Reload children")) {
            view.opened.insert(r.key); view.children(n.oid,0,true);
        }
        if (ImGui::MenuItem("Copy label")) copy(n.label);
        if (ImGui::MenuItem("Copy path")) copy(r.path);
        ImGui::EndPopup();
    }
    ImGui::PopID();
}
static void treePanel() {
    const char* scopes[] = {"All Roots","UI","3D","Core"};
    ImGui::AlignTextToFramePadding(); ImGui::TextColored(rgb(teal),"Scene");
    ImGui::SameLine(); ImGui::SetNextItemWidth(-80); ImGui::Combo("##scope",&g_root_filter,scopes,4);
    ImGui::SameLine(); ImGui::BeginDisabled(!g_py_ready || view.rootsId);
    if (button("Refresh",false,-1)) { view.reload(); g_tree_filter[0]=0; }
    ImGui::EndDisabled();
    tip("Refresh all roots and discard stale references");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##loaded","Filter loaded names and types...",g_tree_filter,
        sizeof(g_tree_filter),ImGuiInputTextFlags_EscapeClearsAll);
    hierarchy.rebuild(view,g_root_filter,g_tree_filter);
    ImGui::AlignTextToFramePadding(); ImGui::TextDisabled(" Name");
    ImGui::SameLine(ImGui::GetWindowWidth()-65); ImGui::TextDisabled("Count");
    if (ImGui::BeginChild("TreeScroll",{0,-step()},ImGuiChildFlags_Borders)) {
        if (!g_py_ready) ImGui::TextDisabled("Waiting for Python...");
        else if (view.rootsId) ImGui::TextDisabled("Loading roots...");
        else if (!view.rootError.empty()) ImGui::TextWrapped("%s",view.rootError.c_str());
        else if (hierarchy.rows.empty()) ImGui::TextDisabled("No matching objects");
        ImGuiListClipper clip;
        clip.Begin((int)hierarchy.rows.size(),step());
        while (clip.Step())
            for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) treeRow(hierarchy.rows[i]);
    }
    ImGui::EndChild();
    if (button("Collapse all")) {
        view.opened.clear(); view.dirty = true; g_tree_filter[0]=0;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Live",&view.live);
    tip("Update roots and open branches every 0.5 s (up to two branches per tick).");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu rows",hierarchy.rows.size());
    if (g_py_ready) hierarchy.sync(view,ImGui::GetTime());
}
static void searchPanel() {
    const char* scopes[] = {"UI Nodes","3D Models","sys.modules"};
    const char* ids[] = {"ui","3d","modules"};
    ImGui::SetNextItemWidth(-1); ImGui::Combo("##scope",&g_search_scope,scopes,3);
    ImGui::SetNextItemWidth(-80);
    bool enter = ImGui::InputTextWithHint("##query","Search and press Enter...",g_search_query,
                    sizeof(g_search_query),ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (button("Search",false,-1) || enter) view.search(g_search_query,ids[g_search_scope]);
    if (view.searchId) ImGui::TextDisabled("Searching...");
    else if (!view.searchError.empty()) ImGui::TextWrapped("%s",view.searchError.c_str());
    else ImGui::TextDisabled("%zu results",view.results.size());
    if (ImGui::BeginChild("Results",{0,0},ImGuiChildFlags_Borders)) {
        int index = 0;
        for (const auto& n : view.results) {
            ImGui::PushID(index++);
            auto pos = ImGui::GetCursorScreenPos();
            float w = avail();
            if (ImGui::Selectable("##hit",n.oid == view.selected.oid,0,{w,ImGui::GetFrameHeight()}))
                select({n.oid,n.label,n.path.empty()?n.label:n.path,""});
            tip(n.path.empty()?n.label.c_str():n.path.c_str());
            textAt({pos.x+2,pos.y+4},w-4,n.label,light);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}
} // namespace nxe_ui

static void draw_object_explorer() {
    using namespace nxe_ui;
    if (!g_show_explorer) return;
    if (panel("Object Explorer",g_show_explorer,panels.tree,236)) {
        tabs(explorer_tab,"Scene Explorer","Object Search");
        if (explorer_tab == 0) treePanel(); else searchPanel();
    }
    ImGui::End();
}

namespace nxe_ui {
static void drawMembers(const json& d,bool methods) {
    const auto& entries = d.at(methods ? "methods" : "attrs");
    const bool collection = d.value("collection",false);
    if (!methods && collection && (view.page.offset || view.page.more())) {
        int page = pager(view.page);
        if (page >= 0) view.inspect(page);
    }
    if (entries.empty()) {
        if (collection && !methods) ImGui::TextDisabled("Empty %s  /  0 items",nxe::field(d,"type").c_str());
        else ImGui::TextDisabled("No %s",methods?"methods":"properties");
        return;
    }
    int columns = methods ? 3 : 4;
    unsigned flags = ImGuiTableFlags_RowBg|ImGuiTableFlags_Resizable|ImGuiTableFlags_ScrollY|
        ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable(methods?"MethodsTable":"PropertiesTable",columns,flags,{0,larger(96,ImGui::GetContentRegionAvail().y)})) return;
    ImGui::TableSetupScrollFreeze(0,1);
    ImGui::TableSetupColumn(methods?"Method":collection?"Key / Index":"Name",ImGuiTableColumnFlags_WidthStretch,1.15f);
    if (!methods) ImGui::TableSetupColumn("Type",ImGuiTableColumnFlags_WidthStretch,.74f);
    ImGui::TableSetupColumn(methods?"Preview":"Value",ImGuiTableColumnFlags_WidthStretch,1.8f);
    ImGui::TableSetupColumn(methods?"Invoke":"Action",ImGuiTableColumnFlags_WidthFixed,collection && !methods ? 78 : 128);
    ImGui::TableHeadersRow();
    int index=0, shown=0;
    for (const auto& a : entries) {
        int rowId = index++;
        auto name=nxe::field(a,"name"), type=nxe::field(a,"type");
        auto val=nxe::field(a,methods?"preview":"val");
        auto target=nxe::field(a,"child_oid");
        if (!nxe::contains(name,g_attr_filter) && !nxe::contains(type,g_attr_filter) &&
            !nxe::contains(val,g_attr_filter)) continue;
        ImGui::PushID(rowId);
        ++shown;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextWrapped("%s",name.c_str());
        if (ImGui::BeginPopupContextItem("##member")) {
            if (ImGui::MenuItem("Copy name")) copy(name);
            if (ImGui::MenuItem("Copy value")) copy(val);
            ImGui::EndPopup();
        }
        if (!methods) {
            ImGui::TableSetColumnIndex(1);
            ImGui::PushStyleColor(ImGuiCol_Text,rgb(type=="Error"?0xfe8a80:teal));
            ImGui::TextWrapped("%s",type.c_str()); ImGui::PopStyleColor();
        }
        ImGui::TableSetColumnIndex(columns-2);
        ImGui::TextWrapped("%s",val.c_str());
        if (ImGui::IsItemClicked()) copy(val);
        tip("Click to copy the displayed value");
        ImGui::TableSetColumnIndex(columns-1);
        if (!target.empty() && !methods) {
            if (button("Inspect",false,-1)) select({target,name+" ("+type+")",view.selected.path+" / "+name,""});
        } else if (methods || a.value("editable",false)) {
            // Only keep explicit edits. Untouched inputs follow the live value.
            auto& buffers = methods ? g_method_args_bufs : g_attr_edit_bufs;
            auto it = buffers.find(name);
            const auto& buf = it != buffers.end() ? it->second : val;
            char tmp[1024]{};
            if (!methods || it != buffers.end()) std::strncpy(tmp,buf.c_str(),sizeof(tmp)-1);
            ImGui::SetNextItemWidth(-48);
            if (ImGui::InputTextWithHint("##input",methods?"args":"value",tmp,sizeof(tmp))) {
                if (!methods && val == tmp) buffers.erase(name);
                else buffers[name]=tmp;
            }
            ImGui::SameLine();
            if (button(methods?"Call":"Set",false,-1)) {
                auto edit = buffers.find(name);
                string input = edit != buffers.end() ? edit->second : methods ? string() : val;
                submit_py("set",{{"oid",nxe::field(d,"oid")},{"op",methods?"invoke":"setattr"},
                    {"attr",name},{methods?"args":"val",input}});
            }
        } else if (button("Copy",false,-1)) copy(val);
        ImGui::PopID();
    }
    if (!shown) {
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
        ImGui::TextDisabled("No matches");
    }
    ImGui::EndTable();
}
static void inspectorBody() {
    if (!view.selected.valid()) { ImGui::TextDisabled("Select an object in Object Explorer."); return; }
    if (view.resetInspector) {
        g_attr_filter[0]=0; inspector_tab=0; view.resetInspector=false;
        ImGui::SetScrollY(0);
    }
    int move=0;
    ImGui::BeginDisabled(view.back.empty()); if (button("<")) move=-1;
    ImGui::EndDisabled(); tip("Back"); ImGui::SameLine();
    ImGui::BeginDisabled(view.forward.empty()); if (button(">")) move=1;
    ImGui::EndDisabled(); tip("Forward"); ImGui::SameLine();
    if (move) { view.travel(move<0); }
    ImGui::BeginDisabled(view.selected.oid.empty());
    if (button("Refresh")) view.refreshSelected();
    ImGui::EndDisabled();
    ImGui::SameLine(); if (button("Copy path")) copy(view.selected.path);
    if (view.selected.oid.empty()) {
        ImGui::SameLine(); if (button("Copy value")) copy(view.selected.scalar);
        ImGui::TextColored(rgb(teal),"%s",view.selected.label.c_str());
        ImGui::TextWrapped("%s",view.selected.path.c_str());
        ImGui::TextDisabled("Read-only preview. Console selection unchanged.");
        readOnly("##scalar",view.selected.scalar,{-1,larger(52,ImGui::GetContentRegionAvail().y)});
        return;
    }
    ImGui::SameLine(); ImGui::TextDisabled("ID %s",view.selected.oid.c_str());
    if (view.inspectId) { ImGui::TextDisabled("Loading..."); return; }
    if (!view.inspectError.empty()) { ImGui::TextWrapped("%s",view.inspectError.c_str()); return; }
    const auto& d = view.details;
    if (!d.is_object() || nxe::field(d,"oid") != view.selected.oid) return;
    static unsigned seenRevision=0;
    if (seenRevision != view.revision) { sync_quick_buffers(d); seenRevision=view.revision; }
    ImGui::PushID(view.selected.oid.c_str());
    string title = view.selected.label.empty() ? nxe::field(d,"name") : view.selected.label;
    ImGui::TextColored(rgb(teal),"%s",title.c_str()); tip(view.selected.path.c_str());
    string repr = nxe::field(d,"repr");
    if (!repr.empty()) {
        ImGui::TextWrapped("%s",repr.c_str());
        if (ImGui::IsItemClicked()) copy(repr);
        tip("Click to copy this preview");
    }
    draw_quick(d,view.selected.oid);
    bool list = d.value("collection",false);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##memberFilter",list?"Filter this page...":"Filter names, types and values...",
        g_attr_filter,sizeof(g_attr_filter),ImGuiInputTextFlags_EscapeClearsAll);
    string first = list?"Items ("+to_string(view.page.total)+")":"Properties ("+to_string(d.at("attrs").size())+")";
    string second = "Methods ("+to_string(d.at("methods").size())+")";
    tabs(inspector_tab,first.c_str(),second.c_str());
    drawMembers(d,inspector_tab==1);
    ImGui::PopID();
}
} // namespace nxe_ui

static void draw_inspector() {
    using namespace nxe_ui;
    if (!g_show_inspector) return;
    if (g_focus_inspector) { ImGui::SetNextWindowFocus(); g_focus_inspector=false; }
    if (panel("Inspector",g_show_inspector,panels.inspector,338)) inspectorBody();
    ImGui::End();
}

#include "nxe_editor.inl"
#include "nxe_console.inl"

namespace nxe_ui {
struct LogLayout {
    uint64_t next = 0;
    float width=0, font=0;
    int level = -1;
    bool newestFirst = true;
    string query, raw;
    nxe::Log::Rows rows;
    std::vector<float> y;
    // Recompute wrapped heights only when the data, filter, or width changes.
    void update(nxe::Log& log, float w) {
        if (next==log.next && width==w && level==log.level && query==log.filter &&
            font==ImGui::GetFontSize() && newestFirst==log.newestFirst &&
            (!log.lines.empty() || (rows.empty() && raw.empty()))) return;
        next=log.next; width=w; level=log.level; query=log.filter;
        font=ImGui::GetFontSize(); newestFirst=log.newestFirst;
        rows=log.visible(); raw=log.copy(true);
        y.assign(1,0);
        for (auto l : rows) {
            float h=ImGui::CalcTextSize(l->text.c_str(),nullptr,false,w).y;
            y.push_back(y.back()+larger(h,font)+7);
        }
    }
};
static LogLayout lineLayout;
static void logRows(nxe::Log& log) {
    auto& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered() && (io.MouseWheel != 0 ||
          (ImGui::IsMouseDown(0) && io.MousePos.x > ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize))) {
        log.follow=false; log.jump=false;
    }
    float width = avail();
    float gutter = ImGui::CalcTextSize(to_string(log.next).c_str()).x+15;
    gutter=larger(32,gutter);
    float wrap = larger(40,width-gutter-5);
    lineLayout.update(log,wrap);
    auto& rows = lineLayout.rows;
    if (rows.empty()) { ImGui::TextDisabled("No matching log lines"); return; }
    auto& y = lineLayout.y;
    float start = ImGui::GetCursorPosY();
    float scroll = ImGui::GetScrollY();
    auto lo = std::upper_bound(y.begin(),y.end(),larger(0,scroll-start))-y.begin()-1;
    auto* dl=ImGui::GetWindowDrawList();
    int first = (int)larger(0,float(lo));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
    for (int i=first; i<(int)rows.size() && y[i]<scroll+ImGui::GetWindowHeight(); ++i) {
        const auto& l=*rows[i];
        string key=to_string(l.id);
        ImGui::PushID(key.c_str());
        float height=y[i+1]-y[i];
        ImGui::SetCursorPosY(start+y[i]);
        auto pos=ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##line",log.selected.count(l.id)!=0,
            ImGuiSelectableFlags_AllowDoubleClick,{width,height})) {
            log.click(l.id,io.KeyCtrl,io.KeyShift,rows);
            if (ImGui::IsMouseDoubleClicked(0)) copy(l.text);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !log.selected.count(l.id))
            log.click(l.id,false,false,rows);
        if (ImGui::BeginPopupContextItem("##copyMenu")) {
            if (ImGui::MenuItem("Copy line")) copy(l.text);
            if (ImGui::MenuItem("Copy selected","Ctrl+C")) copy(log.copy());
            if (ImGui::MenuItem("Select all","Ctrl+A")) log.selectAll(rows);
            if (ImGui::MenuItem("Copy all")) copy(lineLayout.raw);
            if (ImGui::MenuItem("Clear selection")) log.clearSelection();
            ImGui::EndPopup();
        }
        textAt({pos.x,pos.y+3},gutter-9,key,0x999999,true);
        unsigned color=l.level==2?0xff827b:l.level==1?0x9cdba6:l.level==3?0xffdf55:light;
        dl->AddText(nullptr,0,{pos.x+gutter,pos.y+3},ink(color),l.text.c_str(),nullptr,wrap);
        dl->AddLine({pos.x+gutter,pos.y+height-1},{pos.x+width,pos.y+height-1},ink(0x282828));
        ImGui::PopID();
    }
    ImGui::SetCursorPosY(start+y.back());
    ImGui::Dummy({1,1});
    ImGui::PopStyleVar();
    if (log.follow && log.jump) {
        ImGui::SetScrollY(log.newestFirst?0:y.back()+start);
        log.jump=false;
    }
}
static void logBody() {
    auto& log=view.log;
    static char query[200]{};
    static bool textMode = false;
    static int level=0;
    const char* levels[]={"All","Info","Output","Errors","Warnings"};
    ImGui::SetNextItemWidth(-96);
    bool changed=ImGui::InputTextWithHint("##filter","Filter log...",query,sizeof(query),ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::SameLine(); ImGui::SetNextItemWidth(-1);
    changed |= ImGui::Combo("##level",&level,levels,5);
    if (changed) { log.filter=query; log.level=level-1; log.clearSelection(); log.jump=true; }
    if (button(textMode?"Lines":"Text",textMode)) textMode=!textMode;
    tip("Text mode: drag to select part of a line. Ctrl+C copies selected text.");
    ImGui::SameLine();
    if (!textMode) {
        if (button("Select all")) log.selectAll(log.visible());
        ImGui::SameLine(); ImGui::BeginDisabled(log.selected.empty());
        if (button("Copy")) copy(log.copy());
        ImGui::EndDisabled(); tip("Copy selection in chronological order");
        ImGui::SameLine();
    }
    if (button("Copy all")) copy(log.copy(true));
    tip("Copy all matching lines in chronological order");
    float h=larger(56,ImGui::GetContentRegionAvail().y-step());
    if (textMode) {
        lineLayout.update(log,larger(50,avail()-42));
        readOnly("##plain",lineLayout.raw,{-1,h});
    } else {
        if (ImGui::BeginChild("LogScroll",{0,h},ImGuiChildFlags_Borders,ImGuiWindowFlags_AlwaysVerticalScrollbar))
            logRows(log);
        ImGui::EndChild();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive()) {
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl|ImGuiKey_A)) log.selectAll(log.visible());
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl|ImGuiKey_C) && !log.selected.empty()) copy(log.copy());
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) log.clearSelection();
        }
    }
    if (button("Clear")) { log.clear(); lineLayout = {}; }
    if (!textMode) {
        ImGui::SameLine(); if (ImGui::Checkbox("Follow",&log.follow)) log.jump=log.follow;
        ImGui::SameLine();
        if (button(log.newestFirst?"Newest":"Oldest")) { log.newestFirst=!log.newestFirst; log.jump=true; }
    }
    ImGui::SameLine();
    if (textMode) ImGui::TextDisabled("%zu lines",lineLayout.rows.size());
    else if (avail() > ImGui::CalcTextSize("2000/2000").x)
        ImGui::TextDisabled("%zu/%zu",log.selected.size(),lineLayout.rows.size());
    else ImGui::TextDisabled("%zu",log.selected.size());
}
} // namespace nxe_ui

static void draw_log() {
    using namespace nxe_ui;
    if (!g_show_log) return;
    if (panel("Log",g_show_log,panels.log,280)) logBody();
    ImGui::End();
}
