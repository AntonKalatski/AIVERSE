#pragma once
// MARKUP Stage 7A: redaction before anything leaves the device (clipboard,
// saved bundle, Agent Bridge upload). Paint-over regions are opaque black in
// every exported image; text scrubbing replaces developer-listed terms
// (names, project words), absolute local paths and e-mail addresses. The
// original capture in memory is never altered. Redaction is best effort for
// text: it cannot recognise every secret, so the preview stays mandatory.
#include "MarkupImage.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::markup {

struct RedactRect { Point a{}, b{}; }; // normalized, top-left origin, any corner order

class Redactions {
public:
    static constexpr std::size_t MaxRects=32, MaxTerms=16, MinTerm=2, MaxTerm=128;
    bool addRect(RedactRect r) {
        if(rects_.size()>=MaxRects||!validPoint(r.a)||!validPoint(r.b)||r.a.x==r.b.x||r.a.y==r.b.y)return false;
        rects_.push_back(r);return true;
    }
    void undoRect() {if(!rects_.empty())rects_.pop_back();}
    // Comma separated list; whitespace trimmed; empty entries ignored.
    bool setTerms(std::string_view list) {
        std::vector<std::string> terms;
        std::size_t start=0;
        while(start<=list.size()) {
            auto end=list.find(',',start);
            if(end==std::string_view::npos)end=list.size();
            auto t=list.substr(start,end-start);
            while(!t.empty()&&std::isspace(static_cast<unsigned char>(t.front())))t.remove_prefix(1);
            while(!t.empty()&&std::isspace(static_cast<unsigned char>(t.back())))t.remove_suffix(1);
            if(!t.empty()) {
                if(t.size()<MinTerm||t.size()>MaxTerm||terms.size()>=MaxTerms)return false;
                terms.emplace_back(t);
            }
            start=end+1;
        }
        terms_=std::move(terms);return true;
    }
    const std::vector<RedactRect>& rects()const noexcept{return rects_;}
    const std::vector<std::string>& terms()const noexcept{return terms_;}
    // Pixel masks are frame-local; text scrub terms remain in the session.
    void clearRects(){rects_.clear();}
    void clear(){clearRects();terms_.clear();}
private:
    std::vector<RedactRect> rects_;
    std::vector<std::string> terms_;
};

// Conservative cover: every pixel touched by a rectangle becomes opaque black.
inline void applyRedactions(Image& image,std::span<const RedactRect> rects) {
    if(image.width<=0||image.height<=0||image.rgba.size()!=std::size_t(image.width)*image.height*4)return;
    for(const auto& r:rects) {
        const float l=std::min(r.a.x,r.b.x),rr=std::max(r.a.x,r.b.x),t=std::min(r.a.y,r.b.y),b=std::max(r.a.y,r.b.y);
        const int x0=std::clamp(int(std::floor(l*image.width)),0,image.width),
                  x1=std::clamp(int(std::ceil(rr*image.width)),0,image.width),
                  y0=std::clamp(int(std::floor(t*image.height)),0,image.height),
                  y1=std::clamp(int(std::ceil(b*image.height)),0,image.height);
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x) {
            auto* p=image.rgba.data()+(std::size_t(y)*image.width+x)*4;
            p[0]=p[1]=p[2]=0;p[3]=255;
        }
    }
}

namespace detail {
inline bool tokenEnd(char c) noexcept {
    return std::isspace(static_cast<unsigned char>(c))||c=='"'||c=='\''||c=='`'||c=='<'||c=='>'||c=='|'||c==','||c==';'||c==')'||c==']';
}
inline bool iequalAt(std::string_view s,std::size_t i,std::string_view t) noexcept {
    if(i+t.size()>s.size())return false;
    for(std::size_t k=0;k<t.size();++k)
        if(std::tolower(static_cast<unsigned char>(s[i+k]))!=std::tolower(static_cast<unsigned char>(t[k])))return false;
    return true;
}
inline bool tokenStart(std::string_view s,std::size_t i) noexcept {
    return i==0||tokenEnd(s[i-1])||s[i-1]=='='||s[i-1]=='('||s[i-1]=='['||s[i-1]==':';
}
// A local file URL carries the same private path as the bare path:
// file:///Users/x and file:///C:/Users/x are scrubbed after the scheme.
inline bool afterFileScheme(std::string_view s,std::size_t i) noexcept {
    return (i>=7&&iequalAt(s,i-7,"file://")&&tokenStart(s,i-7))||
           (i>=8&&iequalAt(s,i-8,"file:///")&&tokenStart(s,i-8));
}
// Absolute local path starting at i (POSIX home/volume roots, Windows drive,
// UNC, home tilde). Logical ids such as "material:1:2" are not paths.
inline bool pathAt(std::string_view s,std::size_t i) noexcept {
    static constexpr std::string_view roots[]={"/Users/","/home/","/Volumes/","/private/","/var/","/tmp/",
        "/mnt/","/media/","/storage/","/sdcard/","/data/","/root/","/opt/","/srv/","/run/"};
    const bool fileUrl=afterFileScheme(s,i);
    if(!fileUrl&&!tokenStart(s,i))return false;
    for(auto r:roots)if(iequalAt(s,i,r))return true;
    if(i+2<s.size()&&std::isalpha(static_cast<unsigned char>(s[i]))&&s[i+1]==':'&&(s[i+2]=='\\'||s[i+2]=='/'))
        return fileUrl||i==0||!std::isalnum(static_cast<unsigned char>(s[i-1]));
    if(iequalAt(s,i,"\\\\")||iequalAt(s,i,"~/"))return true;
    return false;
}
} // namespace detail

inline std::string scrubText(std::string_view s,std::span<const std::string> terms) {
    std::string out;out.reserve(s.size());
    std::size_t i=0;
    while(i<s.size()) {
        if(detail::pathAt(s,i)) {
            while(i<s.size()&&!detail::tokenEnd(s[i]))++i;
            out+="[path]";continue;
        }
        // e-mail: token with local@domain.tld. A URL authority after "scheme:"
        // ("//user@host/...") is part of a kept URL, not an address.
        if(detail::tokenStart(s,i)&&!(i>0&&s[i-1]==':'&&detail::iequalAt(s,i,"//"))) {
            std::size_t j=i;
            while(j<s.size()&&!detail::tokenEnd(s[j]))++j;
            const auto token=s.substr(i,j-i);
            const auto at=token.find('@');
            if(at!=std::string_view::npos&&at>0&&token.find('.',at)!=std::string_view::npos&&
               token.find('.',at)+1<token.size()&&token.find("://")==std::string_view::npos) {
                out+="[email]";i=j;continue;
            }
        }
        bool hit=false;
        for(const auto& t:terms)
            if(!t.empty()&&detail::iequalAt(s,i,t)){out+="[redacted]";i+=t.size();hit=true;break;}
        if(hit)continue;
        out+=s[i++];
    }
    return out;
}

} // namespace aiverse::markup
