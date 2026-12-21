namespace nxe_ui {
static void watchPanel() {
    auto& watch=view.console.watch;
    if(!watch.visible) return;
    auto r=panels.log;
    const float gap=ImGui::GetIO().DisplaySize.x<1400?7.f:12.f;
    r.y+=r.h+gap;
    r.h=ImGui::GetIO().DisplaySize.y-r.y-gap;
    if(r.h<145) { r.h=185; r.y=ImGui::GetIO().DisplaySize.y-r.h-gap; }
    if(panel("Watch",watch.visible,r,275,145)) {
        static char path[161]{};
        static string notice;
        ImGui::SetNextItemWidth(-56);
        bool enter=ImGui::InputTextWithHint("##watchPath","sel, _, stats['count'] ...",path,sizeof(path),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        tip("Read variables, .fields, integer indices or string keys. Function calls are disabled.");
        ImGui::SameLine();
        if(button("Add",true,-1) || enter) {
            if(watch.add(path)) { path[0]=0; notice.clear(); }
            else notice="Enter a new path (up to 16).";
        }
        if(button(watch.paused?"Resume":"Pause")) {watch.paused=!watch.paused; watch.due=0;}
        ImGui::SameLine();
        const char* times[]={"250 ms","500 ms","1 s","2 s"};
        ImGui::SetNextItemWidth(88);
        if(ImGui::Combo("##interval",&watch.interval,times,4)) watch.due=0;
        ImGui::SameLine();
        bool once=button("Refresh",false,-1);
        if(g_py_ready) view.sampleWatch(ImGui::GetTime(),once);
        if(!notice.empty()) ImGui::TextDisabled("%s",notice.c_str());
        if(!watch.error.empty()) ImGui::TextWrapped("%s",watch.error.c_str());
        if(watch.paths.empty()) {
            ImGui::TextDisabled("Add a variable or item path.");
            ImGui::TextDisabled("Examples:  sel   _   items[0]");
        } else {
            int drop=-1;
            if(ImGui::BeginChild("##watchRows",{0,0},ImGuiChildFlags_Borders)) {
                for(size_t i=0;i<watch.paths.size();++i) {
                    const string& key=watch.paths[i];
                    auto it=watch.values.find(key);
                    string type,error,text;
                    if(it!=watch.values.end()) {
                        type=nxe::field(it->second,"type"); error=nxe::field(it->second,"error");
                        text=nxe::field(it->second,"text");
                    } else text=watch.paused?"Paused":"Waiting...";
                    ImGui::PushID((int)i);
                    auto p=ImGui::GetCursorScreenPos();
                    float w=avail();
                    float tw=smaller(w*.30f,ImGui::CalcTextSize(type.c_str()).x);
                    ImGui::InvisibleButton("##watchName",{w-30,ImGui::GetFrameHeight()});
                    textAt({p.x+1,p.y+4},w-39-tw,key,teal);
                    textAt({p.x+1,p.y+4},w-34,type,muted,true);
                    tip(key.c_str());
                    ImGui::SameLine();
                    if(button("x",false,-1)) drop=(int)i;
                    tip("Remove from Watch");
                    ImGui::PushStyleColor(ImGuiCol_Text,rgb(error.empty()?light:0xff9a84));
                    ImGui::TextWrapped("%s",(error.empty()?text:error).c_str());
                    ImGui::PopStyleColor();
                    if(ImGui::IsItemClicked()) copy(error.empty()?text:error);
                    tip("Copy this value");
                    ImGui::Separator(); ImGui::PopID();
                }
            }
            ImGui::EndChild();
            if(drop>=0) { watch.remove((size_t)drop); notice.clear(); }
        }
    }
    ImGui::End();
}

static void outputNode(const json& node,bool live,const string& parent,int depth=0) {
    if(!node.is_object() || depth>4) return;
    const string key=nxe::field(node,"key");
    const string type=nxe::field(node,"type");
    const string oid=nxe::field(node,"oid");
    string value=nxe::field(node,"text");
    if(node.value("ref",false)) value+="  (ref)";
    bool branch=node.contains("children") && node["children"].is_array() && !node["children"].empty();
    bool open=false;
    string path=parent+key;
    if(branch) {
        open=ImGui::TreeNodeEx("##entries",ImGuiTreeNodeFlags_NoTreePushOnOpen|
            ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_OpenOnDoubleClick|
            (depth==0?ImGuiTreeNodeFlags_DefaultOpen:0),"%s","");
    } else ImGui::Dummy({ImGui::GetFontSize()+4,ImGui::GetFontSize()});
    ImGui::SameLine(0,2);
    float w=avail(), h=ImGui::GetTextLineHeight()+3;
    float inspectWidth=oid.empty()?0:ImGui::CalcTextSize("Inspect").x+20;
    float lineWidth=larger(42,w-inspectWidth);
    float labelWidth=smaller(lineWidth*.46f,ImGui::CalcTextSize(key.c_str()).x+11);
    auto pos=ImGui::GetCursorScreenPos();
    if(ImGui::Selectable("##value",false,0,{lineWidth,h})) copy(value);
    if(ImGui::IsItemHovered()) {
        string full=key+"  /  "+type+"\n"+value+"\nClick to copy preview";
        tip(full.c_str());
    }
    textAt({pos.x,pos.y+1},labelWidth-4,key,teal);
    textAt({pos.x+labelWidth,pos.y+1},lineWidth-labelWidth,value,light);
    if(!oid.empty()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!live);
        if(ImGui::SmallButton("Inspect")) select({oid,key+" ("+type+")",path,""});
        ImGui::EndDisabled();
        if(!live) tip("Hierarchy refreshed. Run the command again to get a live reference.");
    }
    if(open) {
        ImGui::Indent(14);
        int i=0;
        for(auto& entry:node.at("children")) {
            ImGui::PushID(i++); outputNode(entry,live,path,depth+1); ImGui::PopID();
        }
        ImGui::Unindent(14);
    }
    if(node.value("more",0)>0 && (!branch || open)) {
        ImGui::TextDisabled("    + %d more   /   see Inspector",node.value("more",0));
    }
}
static void commandResults(nxe::Script& tab) {
    if(button("Results",!tab.plain)) tab.plain=false;
    ImGui::SameLine();
    if(button("Text",tab.plain)) tab.plain=true;
    tip("Select text and copy with Ctrl+C");
    ImGui::SameLine();
    if(button("Copy all")) copy(tab.text);
    ImGui::SameLine();
    if(button("Clear")) tab.clearOutput();
    if(!view.lastResult.empty() && avail()>365 && (tab.plain || view.methodResult)) {
        const string label=view.methodResult?"Return value":"_";
        ImGui::SameLine(); if(button(view.methodResult?"Inspect return":"Inspect _"))
            select({view.lastResult,label,label,""});
    }
    if(tab.plain) {
        readOnly("##ConsoleOut",tab.text,{-1,larger(68,ImGui::GetContentRegionAvail().y)});
        return;
    }
    if(ImGui::BeginChild("##results",{0,larger(68,ImGui::GetContentRegionAvail().y)},ImGuiChildFlags_Borders)) {
        if(tab.scroll) { ImGui::SetScrollY(0); tab.scroll=false; }
        if(tab.output.empty()) ImGui::TextDisabled("Ctrl+Enter to run. Run an expression alone to inspect it.");
        for(const auto& entry:tab.output) {
            ImGui::PushID(entry.id);
            auto p=ImGui::GetCursorScreenPos();
            float w=avail();
            ImGui::InvisibleButton("##source",{larger(30,w-59),ImGui::GetTextLineHeight()+2});
            textAt({p.x,p.y+1},w-60,"> "+entry.source,entry.error?0xff867f:muted);
            tip(entry.source.c_str());
            ImGui::SameLine();
            if(ImGui::SmallButton("Copy")) copy(entry.text);
            if(!entry.tree.is_object()) {
                ImGui::PushStyleColor(ImGuiCol_Text,rgb(entry.error?0xff9087:light));
                ImGui::TextWrapped("%s",entry.text.c_str()); ImGui::PopStyleColor();
            } else {
                if(!entry.printed.empty()) ImGui::TextWrapped("%s",entry.printed.c_str());
                outputNode(entry.tree,entry.epoch==view.console.epoch,"");
            }
            ImGui::Separator(); ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

static void scriptTabs(nxe::Console& c) {
    static int focus=0, closing=0, rename=0;
    static char title[64]{};
    int close=0;
    ImGui::BeginDisabled(c.scripts.size()>=8);
    if(button("+",true,27)) {c.add();focus=c.current;}
    ImGui::EndDisabled(); tip("New script (up to eight)");
    ImGui::SameLine();
    if(ImGui::BeginTabBar("##scripts",ImGuiTabBarFlags_FittingPolicyScroll|ImGuiTabBarFlags_NoCloseWithMiddleMouseButton)) {
        for(auto& t:c.scripts) {
            bool open=true;
            string name=t.name+"###script"+to_string(t.id);
            if(ImGui::BeginTabItem(name.c_str(),c.scripts.size()>1?&open:nullptr,
                                   focus==t.id?ImGuiTabItemFlags_SetSelected:0)) {
                c.current=t.id; ImGui::EndTabItem();
            }
            if(ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                rename=t.id;
                std::snprintf(title,sizeof(title),"%s",t.name.c_str());
            }
            if(!open) close=t.id;
        }
        ImGui::EndTabBar();
        if(c.current==focus) focus=0;
    }
    if(close) {
        auto* t=c.find(close);
        if(t && (t->dirty || !t->history.empty() || !t->output.empty())) {
            closing=close; ImGui::OpenPopup("Close script?");
        } else c.close(close);
    }
    if(ImGui::BeginPopupModal("Close script?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Discard the script, history and results for this tab?");
        if(button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if(button("Discard")) { c.close(closing); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    if(rename && !ImGui::IsPopupOpen("Rename script")) { ImGui::OpenPopup("Rename script"); }
    if(ImGui::BeginPopupModal("Rename script",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        bool enter=ImGui::InputText("##name",title,sizeof(title),ImGuiInputTextFlags_EnterReturnsTrue);
        bool save=button("Save",true) || enter;
        ImGui::SameLine();
        if(button("Cancel") || save) {
            if(save && title[0] && c.find(rename)) c.find(rename)->name=title;
            rename=0; ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
static void scriptView(nxe::Console& c,nxe::Script& t) {
    ImGui::PushID(t.id);
    bool run=button("Execute",true);
    tip("Ctrl+Enter");
    ImGui::SameLine();
    if(button("History")) ImGui::OpenPopup("##history");
    tip("Up on first line, Down on last line. Alt+Up/Down anywhere.");
    if(ImGui::BeginPopup("##history")) {
        if(t.history.empty()) ImGui::TextDisabled("No commands in this tab");
        int id=0;
        for(auto it=t.history.rbegin();it!=t.history.rend();++it) {
            ImGui::PushID(id++);
            auto p=ImGui::GetCursorScreenPos();
            if(ImGui::Selectable("##cmd",false,0,{320,ImGui::GetTextLineHeight()+3})) {
                t.replace(*it); t.edited();
            }
            textAt(p,315,it->substr(0,it->find('\n')),light); tip(it->c_str());
            ImGui::PopID();
        }
        if(!t.history.empty() && button("Clear history")) {t.history.clear();t.cursor=-1;t.draft.clear();}
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if(button("Watch",c.watch.visible)) c.watch.visible=!c.watch.visible;
    bool showSnippets=avail()>425;
    if(showSnippets) { ImGui::SameLine(); draw_snippets(t); }
    if(avail()>450) {
        ImGui::SameLine(); ImGui::Checkbox("2 s guard",&c.guard);
        tip("Optional Python line timeout. Native calls cannot be interrupted.");
    } else {
        ImGui::SameLine(); if(button("...")) ImGui::OpenPopup("##options");
        if(ImGui::BeginPopup("##options")) {
            ImGui::Checkbox("2 s guard",&c.guard);
            if(!showSnippets) draw_snippets(t);
            ImGui::EndPopup();
        }
    }
    float height=larger(72,std::floor((ImGui::GetContentRegionAvail().y-step())*.49f));
    bool submitted=codeEditor(t,height);
    if(run || submitted) view.runScript();
    commandResults(t);
    ImGui::PopID();
}
} // namespace nxe_ui

static void draw_console() {
    using namespace nxe_ui;
    if(g_show_console) {
        if(panel("Python Console",g_show_console,panels.console,338)) {
            auto& c=view.console;
            scriptTabs(c);
            scriptView(c,c.active());
        }
        ImGui::End();
    }
    watchPanel();
}
