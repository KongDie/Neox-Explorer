// Included from nxe_view.inl. Render-thread actions only enqueue state changes.
namespace nxe_ui {
static void mcpReview(const explorer_mcp::Review& review) {
    using namespace explorer_mcp;
    const auto now=GetTickCount64();
    if(!review.ticket || review.expires<=now || review.decision!=Decision::Waiting) return;
    ImGui::PushID(to_string(review.ticket).c_str());
    ImGui::Separator();
    ImGui::TextColored(rgb(0xf6ad64),"Review Python command  /  %u s left",
                       unsigned((review.expires-now+999)/1000));
    ImGui::TextWrapped("sel = %s",review.ref.empty()?"F7 selection at execution":review.ref.c_str());
    readOnly("##command",review.code,{-1,116});
    ImGui::TextDisabled("%u bytes  /  Output will be sent to the client",(unsigned)review.code.size());
    bool reject=button("Reject",false,104);
    ImGui::SameLine();
    bool approve=button("Approve once",true,158);
    if(approve || reject) {
        std::lock_guard<std::mutex> guard(ui.lock);
        if(ui.review.ticket==review.ticket && ui.review.decision==Decision::Waiting)
            ui.review.decision=approve ? Decision::Approve : Decision::Reject;
    }
    ImGui::PopID();
}

static void mcpLevels(explorer_mcp::Level level, uint64_t generation, const explorer_mcp::Review& review) {
    using namespace explorer_mcp;
    static uint64_t confirm=0;
    if(ImGui::IsWindowAppearing()) confirm=0;
    const float width=(avail()-2*ImGui::GetStyle().ItemSpacing.x)/3;
    if(button("Review all",level==Level::Review,width)) {
        confirm=0;
        ui.setLevel(Level::Review);
    }
    ImGui::SameLine();
    if(button("Limited",level==Level::Limited,width)) {
        confirm=0;
        ui.setLevel(Level::Limited);
    }
    ImGui::SameLine();
    if(level==Level::Unrestricted) ImGui::PushStyleColor(ImGuiCol_Button,rgb(0x914343));
    if(button("Unrestricted",false,-1) && level!=Level::Unrestricted) confirm=generation;
    if(level==Level::Unrestricted) ImGui::PopStyleColor();
    if(confirm==generation || level==Level::Unrestricted) {
        ImGui::PushStyleColor(ImGuiCol_Text,rgb(0xffad85));
        ImGui::TextWrapped("Local clients with the token can run Python without review. Scripts can change files and game state.");
        ImGui::PopStyleColor();
        if(confirm==generation) {
            if(button("Cancel",false,104)) confirm=0;
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,rgb(0x914343));
            if(button("Enable unrestricted")) {
                confirm=0;
                ui.setLevel(Level::Unrestricted);
            }
            ImGui::PopStyleColor();
        }
    } else if(level==Level::Review) {
        ImGui::TextWrapped("Approve each command here within 45 seconds.");
    } else {
        ImGui::TextWrapped("Run limited expressions. Review scripts as drafts.");
    }
    if(confirm!=generation && level==Level::Review) mcpReview(review);
}

static void mcpPanel() {
    using namespace explorer_mcp;
    auto& c=view.console;
    const int active=ui.port.load();
    static char port[12]{};
    static int tabId=0, resultId=0;
    bool awaiting, unrestricted;
    std::deque<Entry> echoes;
    {
        std::lock_guard<std::mutex> guard(ui.lock);
        echoes.swap(ui.echoes);
        awaiting=!ui.draft.empty() || ui.review.ticket;
        unrestricted=ui.level==Level::Unrestricted;
    }
    for(auto& entry:echoes) {
        auto* tab=c.find(tabId);
        if(!tab && c.scripts.size()<8) {
            c.scripts.emplace_back(++c.serial);
            tab=&c.scripts.back();
            tabId=tab->id;
            tab->name="MCP";
        }
        if(!tab) { view.log.append(1,"MCP result available via nxe_console_history. All tabs are in use."); continue; }
        nxe::CommandOutput out;
        out.id=--resultId;
        out.source=entry.input;
        out.text=entry.output;
        out.error=entry.error;
        tab->append(std::move(out));
    }
    ImGui::SameLine();
    if(awaiting || unrestricted) ImGui::PushStyleColor(ImGuiCol_Button,rgb(unrestricted?0x914343:0xa56b27));
    if(button("MCP",active && !awaiting && !unrestricted)) {
        std::snprintf(port,sizeof(port),"%d",ui.preferred.load());
        ImGui::OpenPopup("##localMcp");
    }
    if(awaiting || unrestricted) ImGui::PopStyleColor();
    tip(unrestricted?"Unrestricted Python enabled":awaiting?"Command or draft awaiting review":"Local MCP server and console permissions");
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x*.5f,44},ImGuiCond_Always,{.5f,0});
    ImGui::SetNextWindowSize({450,0});
    ImGui::SetNextWindowSizeConstraints({0,0},{450,larger(180,ImGui::GetIO().DisplaySize.y-52)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,12));
    if(ImGui::BeginPopup("##localMcp")) {
        ImGui::TextUnformatted("MCP server");
        ImGui::SameLine();
        ImGui::TextColored(rgb(active?teal:muted),"%s",active?"Listening":"Stopped");
        ImGui::SameLine(368);
        if(button("Close")) ImGui::CloseCurrentPopup();
        ImGui::Separator();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Port");
        ImGui::SameLine();
        ImGui::BeginDisabled(ui.target || active);
        ImGui::SetNextItemWidth(95);
        ImGui::InputText("##port",port,sizeof(port),ImGuiInputTextFlags_CharsDecimal|ImGuiInputTextFlags_AutoSelectAll);
        ImGui::EndDisabled();
        const int value=parsePort(port);
        ImGui::SameLine();
        const bool pending=ui.target.load()!=active;
        ImGui::BeginDisabled(pending || (!active && (!value || !g_py_ready)));
        if(button(active?"Stop server":"Start server",!active,132)) {
            ui.setLevel(Level::Off);
            ui.target=active?0:value;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("Local only");
        string token,notice,draft;
        Level level;
        Review review;
        uint64_t generation;
        {
            std::lock_guard<std::mutex> guard(ui.lock);
            token=ui.key;
            notice=ui.notice;
            draft=ui.draft;
            level=ui.level;
            review=ui.review;
            generation=ui.generation;
        }
        if(!g_py_ready) ImGui::TextDisabled("Waiting for Python...");
        else if(!value) ImGui::TextColored(rgb(0xf6ad64),"Enter a port from 1 to 65535.");
        else if(!notice.empty()) ImGui::TextWrapped("%s",notice.c_str());
        string url=address(active?active:value);
        if(active || value) ImGui::TextColored(rgb(teal),"%s",url.c_str());
        if(!active) {
            bool reset=ui.resetKey;
            if(ImGui::Checkbox("Replace saved token on next start",&reset)) ui.resetKey=reset;
            ImGui::TextDisabled("Starting the server allows authenticated local clients.");
        } else {
            if(button("Copy URL")) copy(url);
            ImGui::SameLine();
            if(button("Copy token")) copy(token);
            ImGui::SameLine();
            if(button("Copy Codex config"))
                copy("[mcp_servers.neox-explorer]\nurl = \""+url+"\"\nhttp_headers = { Authorization = \"Bearer "+token+"\" }\n");
            tip("Includes a secret token. Paste into your private Codex config.toml only.");
            ImGui::TextDisabled("Keep the token and copied config private.");
            ImGui::Separator();
            bool allow=level!=Level::Off;
            if(ImGui::Checkbox("Console access",&allow)) {
                ui.setLevel(allow?Level::Limited:Level::Off);
            }
            if(!allow) ImGui::TextDisabled("Only the six object and status tools are enabled.");
            else {
                mcpLevels(level,generation,review);
                auto& tab=c.active();
                ImGui::BeginDisabled(tab.output.empty());
                if(button("Share last result") && !tab.output.empty()) {
                    auto& last=tab.output.front();
                    auto text=last.text;
                    if(text.size()>4096) {
                        size_t length=4096;
                        while(length && (text[length]&0xc0)==0x80) --length;
                        text.resize(length);
                        text+="...";
                    }
                    ui.record({"Shared from F7",text,last.error},false,generation);
                    view.log.append(0,"Last output shared with connected MCP clients.");
                }
                ImGui::EndDisabled();
                tip("Make up to 4096 bytes of this tab's last output available to all authenticated MCP clients.");
                ImGui::SameLine();
                ImGui::TextDisabled("Tab: %.24s",tab.name.c_str());
                if(!draft.empty()) {
                    ImGui::Separator();
                    ImGui::TextColored(rgb(0xf6ad64),"Untrusted draft / review before running");
                    readOnly("##incoming",draft,{-1,104});
                    ImGui::BeginDisabled(c.scripts.size()>=8);
                    bool open=button("Open as new tab",true);
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if(button("Discard") || open) {
                        std::lock_guard<std::mutex> guard(ui.lock);
                        if(ui.draft==draft && open && c.scripts.size()<8) {
                            c.scripts.emplace_back(++c.serial);
                            auto& t=c.scripts.back();
                            t.name="MCP draft "+to_string(t.id);
                            t.replace(draft);
                            g_show_console=true;
                            view.log.append(0,"Review "+t.name+" in Python Console. Nothing was executed.");
                        }
                        if(ui.draft==draft) ui.draft.clear();
                    }
                    if(c.scripts.size()>=8) ImGui::TextDisabled("Close a script tab to make space.");
                }
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
} // namespace nxe_ui
