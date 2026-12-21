// Reuse the original JSON transport. Register a request only after a successful submission.
static bool send_existing_request(int rid, const std::string& action, const json& payload) {
    if (!g_py_ready || !g_fn_submit) return false;
    std::string pstr = payload.dump();

    int gs = pPyEnsure();
    void* res = pPyCallFunc(g_fn_submit, "iss", rid, action.c_str(), pstr.c_str());
    bool accepted = res != nullptr;
    if (res) pPyDecRef(res);
    if (pPyErrOcc && pPyErrOcc()) pPyErrClr();
    pPyRelease(gs);
    return accepted;
}

static std::string read_existing_results() {
    if (!g_py_ready || !g_fn_poll) return {};
    std::string raw;
    int gs = pPyEnsure();
    void* res = pPyCallObj(g_fn_poll, nullptr);
    if (res) {
        const char* s = pPyAsUtf8(res);
        if (s && s[0] != '\0') raw = s;
        pPyDecRef(res);
    }
    if (pPyErrOcc && pPyErrOcc()) pPyErrClr();
    pPyRelease(gs);

    return raw;
}
