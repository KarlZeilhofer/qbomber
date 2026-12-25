#pragma once

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace qb {
// A single static texture keeps the floor, steel and wood in the same draw batch.
// Bake at higher resolution than a logical cell so edges stay clean at 4K.
class Materials {
    static constexpr int side=128;
    SDL_Texture* image_{};
    static SDL_Color shade(SDL_Color c,float light) {
        auto channel=[&](int v){return Uint8(std::clamp(int(v*light),0,255));};
        return {channel(c.r),channel(c.g),channel(c.b),255};
    }
    static SDL_Color paint(int kind,float x,float y,float noise) {
        auto box=[](float x,float y,float width,float height,float cut) {
            return std::max({std::abs(x)-width,std::abs(y)-height,
                             std::abs(x)+std::abs(y)-width-height+cut});
        };
        float u=x-.5f,v=y-.5f;
        float seam=std::min({x,y,1-x,1-y});
        SDL_Color slate=kind==1?SDL_Color{37,60,71,255}:SDL_Color{33,54,66,255};
        if (kind<2) {
            float light=1.05f-.16f*y+noise*.05f;
            if (seam<.012f) light*=.7f;
            else if (y<.03f || x<.026f) light+=.10f;
            if (std::abs(std::abs(u)-.39f)<.024f && std::abs(std::abs(v)-.39f)<.015f) light-=.15f;
            return shade(slate,light);
        }
        if (kind==2) {
            if (box(u,v,.49f,.49f,.07f)>0) return {10,24,33,255};
            float top=box(u,v+.09f,.48f,.39f,.075f);
            if (top>0) {
                float light=.95f-.35f*(y-.8f)*5;
                if (std::abs(u)>.37f) light*=.65f;
                if (std::abs(u)<.23f && y>.86f && y<.915f) light*=.52f;
                return shade({40,68,83,255},light);
            }
            float light=1.12f-.30f*y-.09f*x+noise*.034f;
            if (top>-.038f) light*=y<.1f || x<.06f ? 1.48f : .63f;
            else if (top>-.064f) light*=.79f;
            else if (top>-.08f) light*=1.24f;
            float rivet=std::hypot(std::abs(u)-.34f,std::abs(v+.09f)-.257f);
            if (rivet<.042f) light*=rivet<.022f ? 1.26f : .48f;
            if (std::abs(v+.09f)<.025f && std::abs(u)<.14f) light*=.82f;
            return shade({81,119,135,255},light);
        }
        float top=box(u,v+.087f,.455f,.373f,.035f);
        if (top>0) {
            if (box(u,v,.46f,.46f,.045f)>0) return shade(slate,.66f);
            bool strap=std::abs(std::abs(u)-.339f)<.06f;
            return shade(strap ? SDL_Color{165,91,46,255}:SDL_Color{98,50,31,255},1.26f-.65f*y+.07f*noise);
        }
        float grain=.04f*std::sin(147*x+2*std::sin(11*y))+.06f*noise;
        float d1=std::abs((v+.087f)*1.22f-u),d2=std::abs((v+.087f)*1.22f+u);
        float light=1.08f-.22f*y+grain;
        if (std::abs(std::abs(u)-.12f)<.014f) light*=.45f;
        if (std::min(d1,d2)<.115f) light=.52f+grain;
        if (std::min(d1,d2)<.075f) light=1.43f+grain-(d1<.075f ? .0f : .19f);
        if (top>-.109f) light=top>-.086f ? 1.33f+grain-.28f*y : .52f;
        if (top>-.025f) light=y<.08f || x<.08f ? 1.8f : .66f;
        if (std::hypot(std::abs(u)-.37f,std::abs(v+.087f)-.29f)<.033f) light=.49f;
        return shade({178,102,49,255},light);
    }
public:
    ~Materials() { SDL_DestroyTexture(image_); }
    bool load(SDL_Renderer* renderer) {
        constexpr int stride=side+2;
        auto* surface=SDL_CreateRGBSurfaceWithFormat(0,4*stride,stride,32,SDL_PIXELFORMAT_RGBA32);
        if (!surface) return false;
        unsigned seed=387;
        for (int kind=0;kind<4;++kind) for (int y=0;y<stride;++y) {
            auto* row=reinterpret_cast<SDL_Color*>(static_cast<Uint8*>(surface->pixels)+y*surface->pitch);
            for (int x=0;x<stride;++x) {
                seed=seed*1664525u+1013904223u;
                row[kind*stride+x]=paint(kind,std::clamp((x-.5f)/side,0.f,1.f),
                    std::clamp((y-.5f)/side,0.f,1.f),float(seed>>16)/32768.f-1);
            }
        }
        image_=SDL_CreateTextureFromSurface(renderer,surface);
        SDL_FreeSurface(surface);
        return image_!=nullptr;
    }
    void draw(SDL_Renderer* renderer,int kind,float x,float y,float size) const {
        SDL_Rect src{kind*(side+2)+1,1,side,side};
        SDL_FRect dst{x,y,size+.35f,size+.35f};
        SDL_RenderCopyF(renderer,image_,&src,&dst);
    }
};
}
