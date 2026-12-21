// Match the supplied Dear ImGui 1.93 input state. ImGui owns cursor movement,
// selection, IME, scrolling and clipboard. Only glyph colors and gutter are drawn here.
#include "imgui_internal.h"
namespace nxe_ui {
struct PythonColors {
    char multiline=0;
    static bool word(unsigned char c) { return c=='_' || c>=128 || std::isalnum(c); }
    static bool keyword(const string& s) {
        static const std::unordered_set<string> keywords={
            "and","as","assert","async","await","break","case","class","continue","def",
            "del","elif","else","except","finally","for","from","global","if","import",
            "in","is","lambda","match","nonlocal","not","or","pass","raise","return",
            "try","while","with","yield"};
        return keywords.count(s)!=0;
    }
    template<class Emit> void line(const char* p,const char* end, Emit emit) {
        while(p<end) {
            const char* begin=p;
            unsigned color=light;
            if(multiline || *p=='\'' || *p=='"') {
                char quote=multiline ? multiline : *p;
                if(!multiline) {
                    if(end-p>=3 && p[1]==quote && p[2]==quote) { multiline=quote; p+=3; }
                    else ++p;
                }
                while(p<end) {
                    if(*p=='\\' && p+1<end) { p+=2; continue; }
                    if(*p==quote) {
                        if(!multiline) { ++p; break; }
                        if(end-p>=3 && p[1]==quote && p[2]==quote) {p+=3; multiline=0; break;}
                    }
                    ++p;
                }
                color=0xe7c687;
            } else if(*p=='#') {
                p=end; color=0x8baf90;
            } else if(std::isdigit((unsigned char)*p)) {
                ++p;
                while(p<end && (word(*p) || *p=='.')) ++p;
                color=0xb4de97;
            } else if(word(*p)) {
                while(p<end && word(*p)) ++p;
                string token(begin,p);
                if(keyword(token)) color=0xd8a1ef;
                else if(token=="True" || token=="False" || token=="None") color=0x82bfff;
                else if(token=="sel" || token=="_") color=teal;
                else if(p<end && *p=='(') color=0x93cbff;
            } else ++p;
            emit(begin,p,color);
        }
    }
};

static bool codeEditor(nxe::Script& tab, float height) {
    const auto& io=ImGui::GetIO();
    auto* parent=ImGui::GetCurrentWindow();
    const auto& style=ImGui::GetStyle();
    const float fontSize=ImGui::GetFontSize();
    auto* font=ImGui::GetFont();
    const int lines=1+(int)std::count(tab.code.data(),tab.code.data()+std::strlen(tab.code.data()),'\n');
    const float gutter=larger(32,ImGui::CalcTextSize(to_string(lines).c_str()).x+14);
    ImVec2 origin=ImGui::GetCursorScreenPos();
    auto* dl=ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin,{origin.x+gutter,origin.y+height},ink(0x191b1a));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+gutter);
    const ImGuiID id=ImGui::GetID("##PyCode");
    auto* state=ImGui::GetInputTextState(id);
    int direction=0;
    if(state && ImGui::GetActiveID()==id && !state->HasSelection() && !io.KeyCtrl && !io.KeyShift && !io.KeySuper) {
        const char* input=state->GetText();
        int cursor=state->GetCursorPos();
        if(ImGui::IsKeyPressed(ImGuiKey_UpArrow,ImGuiInputFlags_None,id) &&
           (io.KeyAlt || !std::memchr(input,'\n',cursor))) direction=-1;
        if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,ImGuiInputFlags_None,id) &&
           (io.KeyAlt || !std::strchr(input+cursor,'\n'))) direction=1;
    }
    ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor,rgb(0xf9f9f9));
    bool run=ImGui::InputTextMultiline("##PyCode",tab.code.data(),tab.code.size(),{-1,height},
        ImGuiInputTextFlags_AllowTabInput|ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopStyleColor(2);
    state=ImGui::GetInputTextState(id);
    if(ImGui::IsItemEdited()) tab.edited();
    if(direction && state && tab.historyMove(direction)) state->ReloadUserBufAndMoveToEnd();
    if(parent->DC.ChildWindows.empty()) return run;
    auto* child=parent->DC.ChildWindows.back();
    if(child->ChildId!=id || child->SkipItems) return run;
    const ImVec2 pad=style.FramePadding;
    float sx=state && ImGui::GetActiveID()==id ? state->Scroll.x : 0;
    const float startX=child->Pos.x+pad.x-sx;
    float y=child->Pos.y+pad.y-child->Scroll.y;
    auto* glyphs=child->DrawList;
    auto clip=child->InnerClipRect;
    clip.Min.x=larger(clip.Min.x,child->Pos.x+pad.x);
    glyphs->PushClipRect(clip.Min,clip.Max,false);
    dl->PushClipRect(origin,{origin.x+gutter,origin.y+height},true);
    PythonColors lex;
    int number=1;
    const char* p=tab.code.data();
    const char* end=p+std::strlen(p);
    while(p<=end && y<clip.Max.y) {
        const char* lineEnd=std::find(p,end,'\n');
        bool visible=y+fontSize>clip.Min.y;
        if(visible) {
            string num=to_string(number);
            dl->AddText({origin.x+gutter-8-ImGui::CalcTextSize(num.c_str()).x,y},ink(0x858d88),num.c_str());
        }
        float x=startX;
        lex.line(p,lineEnd,[&](const char* a,const char* b,unsigned color) {
            if(!visible || x>=clip.Max.x) return;
            float width=font->CalcTextSizeA(fontSize,FLT_MAX,0,a,b).x;
            if(x+width>=clip.Min.x) glyphs->AddText(font,fontSize,{x,y},ink(color),a,b);
            x+=width;
        });
        if(lineEnd==end) break;
        p=lineEnd+1; ++number; y+=fontSize;
    }
    dl->PopClipRect(); glyphs->PopClipRect();
    return run;
}
} // namespace nxe_ui
