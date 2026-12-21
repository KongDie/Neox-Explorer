static std::string g_edit_oid;
static bool  g_q_vis = true;
static float g_q_pos[3] = {0, 0, 0};
static float g_q_scale[3] = {1, 1, 1};
static float g_q_rot = 0.0f;
static int   g_q_op = 255;
static int   g_q_z = 0;
static char  g_q_text[1024] = "";
static std::unordered_map<std::string, std::string> g_attr_edit_bufs;
static std::unordered_map<std::string, std::string> g_method_args_bufs;

static void sync_quick_buffers(const json& d) {
    g_edit_oid = d.value("oid", "");
    g_attr_edit_bufs.clear();
    g_method_args_bufs.clear();
    if (d.contains("cc") && !d["cc"].is_null()) {
        const auto& c = d["cc"];
        g_q_vis = c.value("visible", true);
        if (c.contains("pos")) { g_q_pos[0] = c["pos"][0]; g_q_pos[1] = c["pos"][1]; }
        if (c.contains("scale")) { g_q_scale[0] = c["scale"][0]; g_q_scale[1] = c["scale"][1]; }
        g_q_rot = c.value("rotation", 0.0f);
        g_q_op = c.value("opacity", 255);
        g_q_z = c.value("zorder", 0);
        std::string txt = c.value("text", "");
        std::strncpy(g_q_text, txt.c_str(), sizeof(g_q_text) - 1);
        g_q_text[sizeof(g_q_text) - 1] = 0;
    } else if (d.contains("m3d") && !d["m3d"].is_null()) {
        const auto& m = d["m3d"];
        g_q_vis = m.value("visible", true);
        if (m.contains("pos")) { g_q_pos[0] = m["pos"][0]; g_q_pos[1] = m["pos"][1]; g_q_pos[2] = m["pos"][2]; }
        if (m.contains("scale")) { g_q_scale[0] = m["scale"][0]; g_q_scale[1] = m["scale"][1]; g_q_scale[2] = m["scale"][2]; }
    }
}

static void draw_quick(const json& g_inspect_data, const std::string& oid) {
    if (g_inspect_data.contains("cc") && !g_inspect_data["cc"].is_null()) {
        const auto& c = g_inspect_data["cc"];
        if (ImGui::CollapsingHeader("Cocos UI Transform & Properties", 0)) {
            if (c.contains("path")) ImGui::TextDisabled("Path: %s", c["path"].get<std::string>().c_str());
            if (c.contains("file") && !c["file"].get<std::string>().empty())
                ImGui::TextColored(ImVec4(0.85f, 0.65f, 0.45f, 1.0f), "CSB: %s", c["file"].get<std::string>().c_str());
            if (c.contains("visible")) {
                if (ImGui::Checkbox("Visible (Active)", &g_q_vis))
                    submit_py("set", {{"oid", oid}, {"op", "visible"}, {"val", g_q_vis}});
            }
            if (c.contains("pos")) {
                ImGui::SetNextItemWidth(170);
                ImGui::InputFloat2("Position", g_q_pos);
                ImGui::SameLine();
                if (ImGui::Button("Apply##pos"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_pos"}, {"val", {g_q_pos[0], g_q_pos[1]}}});
            }
            if (c.contains("scale")) {
                ImGui::SetNextItemWidth(170);
                ImGui::InputFloat2("Scale", g_q_scale);
                ImGui::SameLine();
                if (ImGui::Button("Apply##sc"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_scale"}, {"val", {g_q_scale[0], g_q_scale[1]}}});
            }
            if (c.contains("rotation")) {
                ImGui::SetNextItemWidth(90);
                ImGui::InputFloat("Rotation", &g_q_rot);
                ImGui::SameLine();
                if (ImGui::Button("Apply##rot"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_rot"}, {"val", g_q_rot}});
            }
            if (c.contains("opacity")) {
                ImGui::SetNextItemWidth(90);
                ImGui::InputInt("Opacity", &g_q_op);
                ImGui::SameLine();
                if (ImGui::Button("Apply##op"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_opacity"}, {"val", g_q_op}});
            }
            if (c.contains("zorder")) {
                ImGui::SetNextItemWidth(90);
                ImGui::InputInt("ZOrder", &g_q_z);
                ImGui::SameLine();
                if (ImGui::Button("Apply##z"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_zorder"}, {"val", g_q_z}});
            }
            if (c.contains("text")) {
                ImGui::SetNextItemWidth(220);
                ImGui::InputText("Text", g_q_text, sizeof(g_q_text));
                ImGui::SameLine();
                if (ImGui::Button("Apply##txt"))
                    submit_py("set", {{"oid", oid}, {"op", "cc_text"}, {"val", std::string(g_q_text)}});
            }
        }
    }

    if (g_inspect_data.contains("m3d") && !g_inspect_data["m3d"].is_null()) {
        const auto& m = g_inspect_data["m3d"];
        if (ImGui::CollapsingHeader("NeoX 3D Transform", 0)) {
            if (m.contains("file")) ImGui::TextDisabled("Res: %s", m["file"].get<std::string>().c_str());
            if (ImGui::Checkbox("Visible##m3d", &g_q_vis))
                submit_py("set", {{"oid", oid}, {"op", "visible"}, {"val", g_q_vis}});
            if (m.contains("pos")) {
                ImGui::SetNextItemWidth(210);
                ImGui::InputFloat3("Position##3d", g_q_pos);
                ImGui::SameLine();
                if (ImGui::Button("Apply##3dp"))
                    submit_py("set", {{"oid", oid}, {"op", "m3d_pos"}, {"val", {g_q_pos[0], g_q_pos[1], g_q_pos[2]}}});
            }
            if (m.contains("scale")) {
                ImGui::SetNextItemWidth(210);
                ImGui::InputFloat3("Scale##3d", g_q_scale);
                ImGui::SameLine();
                if (ImGui::Button("Apply##3ds"))
                    submit_py("set", {{"oid", oid}, {"op", "m3d_scale"}, {"val", {g_q_scale[0], g_q_scale[1], g_q_scale[2]}}});
            }
        }
    }

}
static void draw_snippets(nxe::Script& script) {
    static int snip = 0;
    const char* snips[] = {"Snippets...", "List UI Layers", "List 3D Models", "Inspect sel", "Check GK.g_avatar"};
    ImGui::SetNextItemWidth(130);
    if (ImGui::Combo("##Snips", &snip, snips, 5) && snip > 0) {
        const char* code = "";
        if (snip == 1) code = "rs = cc.Director.getInstance().getRunningScene()\nfor c in rs.getChildren(): print(type(c).__name__, c.getName(), c.isVisible())";
        if (snip == 2) code = "sc = world.get_active_scene()\nprint('scene:', sc)\nif sc: print([(m.name, m.filename) for m in sc.get_models()[:20]])";
        if (snip == 3) code = "print('sel =', repr(sel))\nprint([a for a in dir(sel) if not a.startswith('__')][:40])";
        if (snip == 4) code = "print('avatar:', GK.g_avatar, 'world:', GK.g_world_mgr.get_current_world())";
        script.replace(code); script.edited();
        snip = 0;
    }

}
