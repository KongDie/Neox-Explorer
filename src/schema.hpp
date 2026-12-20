#pragma once
#include "channel.hpp"
// Show the data contract without reading values or invoking object methods.
#include <xmoonb/view.hpp>
class Schema final : public xmoonb::Mod {
    std::optional<xmoonb::Game> game;
public:
    void onLoad(xmoonb::Context& c) override {
        auto view=c.find<NXGameV1>(NX_GAME,NX_GAME_VERSION);
        if(view) {
            game.emplace(*view);
            c.command("gameapi","[path]  list roots or declared children and members");
        }
    }
    void onCommand(xmoonb::Context& c,const std::string&,const std::string& args) override {
        if(!game) {c.log("Game API unavailable");return;}
        try {
            auto show=[&](const xmoonb::GameObject& obj) {
                auto info=obj.info();
                c.log(std::string(info.path)+" ("+info.type+")");
            };
            if(args.empty()) {
                for(auto& root:game->roots()) show(root);
                return;
            }
            auto obj=game->find(args);
            show(obj);
            for(auto& child:obj.children()) show(child);
            for(auto& m:obj.members()) c.log(xmoonb::signature(m));
        }catch(const xmoonb::GameError& e){c.log(e.what());}
    }
};
