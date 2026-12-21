// Present only copies messages. No Python calls, GIL waits or host callbacks
// are allowed while rendering or holding the frame lock.
struct BridgeRequest {
    int id;
    std::string action, payload;
    nxe::Clock::time_point sent;
};
static std::mutex bridge_lock;
static std::deque<BridgeRequest> outbound;
static std::deque<std::string> inbound;
static std::atomic<bool> needs_poll{false};

static bool send_existing_request(int rid, const std::string& action, const json& payload) {
    if (!g_py_ready) return false;
    BridgeRequest request{rid, action, payload.dump(), nxe::Clock::now()};
    std::lock_guard<std::mutex> guard(bridge_lock);
    if (outbound.size() >= 64) return false;
    outbound.push_back(std::move(request));
    return true;
}

static void read_existing_results() {
    std::deque<std::string> replies;
    {
        std::lock_guard<std::mutex> guard(bridge_lock);
        replies.swap(inbound);
    }
    for (const auto& batch : replies) view.batch(batch);
    view.expire();
    needs_poll = !view.pending.empty();
}

// Called only by the framework update callback. Never hold bridge_lock
// while acquiring the GIL, submitting requests or serializing replies.
static void service_bridge() {
    std::deque<BridgeRequest> requests;
    {
        std::lock_guard<std::mutex> guard(bridge_lock);
        if (inbound.size() >= 32 || (outbound.empty() && !needs_poll)) return;
        for (int i = 0; i < 16 && !outbound.empty(); ++i) {
            requests.push_back(std::move(outbound.front()));
            outbound.pop_front();
        }
    }
    std::string reply;
    json failed = json::array();
    {
        Gil gil;
        for (const auto& req : requests) {
            if (nxe::Clock::now() - req.sent >= std::chrono::seconds(15)) continue;
            void* result = pPyCallFunc(g_fn_submit, "iss", req.id, req.action.c_str(), req.payload.c_str());
            if (result) pPyDecRef(result);
            else {
                pPyErrClr();
                failed.push_back({{"id",req.id},{"action",req.action},{"ok",false},
                                  {"error","Python submission failed"}});
            }
        }
        void* result = pPyCallObj(g_fn_poll, nullptr);
        if (result) {
            const char* text = pPyAsUtf8(result);
            if (text) reply = text;
            pPyDecRef(result);
        }
    }
    if (reply.empty() && failed.empty()) return;
    auto errors = failed.empty() ? std::string() : failed.dump();
    std::lock_guard<std::mutex> guard(bridge_lock);
    if (!reply.empty()) inbound.push_back(std::move(reply));
    if (!errors.empty()) inbound.push_back(std::move(errors));
}
