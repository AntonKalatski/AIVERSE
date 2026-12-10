#include "apps/studio-native/StudioMarkupAgentRequest.h"
#include <cstdlib>
#include <iostream>
using namespace aiverse::studio;
static unsigned count=0;
static void check(bool ok){if(!ok){std::cerr<<"MARKUP agent review check "<<count+1<<" failed\n";std::abort();}++count;}
int main(){
    const std::string id(64,'a');
    const auto prompt=markupAgentPrompt(id,"game","Fix wall light",true);
    check(prompt.has_value());
    check(prompt->find(id)!=std::string::npos&&prompt->find("Fix wall light")!=std::string::npos);
    check(prompt->find("Images are not included")!=std::string::npos);
    check(markupAgentPrompt(id,"scene","Door",false).has_value());
    check(!markupAgentPrompt(id,"scene","Door",true));
    check(!markupAgentPrompt("../outside","game","Fix",false));
    check(!markupAgentPrompt(id,"other","Fix",false));
    check(!markupAgentPrompt(id,"game","",false));
    check(!markupAgentPrompt(id,"game",std::string("a\0b",3),false));
    check(!markupAgentPrompt(id,"game",std::string(kMarkupAgentPromptMaxBytes,'x'),false));
    StudioMarkupAgentReview review;
    check(!review.issue(0,"project",id,*prompt));
    const auto token=review.issue(1,"project",id,*prompt);
    check(token.has_value());
    check(!review.consume(2,"project",id,*token,*prompt));
    check(!review.consume(1,"other",id,*token,*prompt));
    check(!review.consume(1,"project",std::string(64,'b'),*token,*prompt));
    check(!review.consume(1,"project",id,*token,"different prompt"));
    check(review.consume(1,"project",id,*token,*prompt));
    check(!review.consume(1,"project",id,*token,*prompt));
    const auto next=review.issue(1,"project",id,*prompt);
    check(next&&*next!=*token);
    review.retire(2);check(review.matches(1,"project",id,*next,*prompt));
    review.retire(1);check(!review.matches(1,"project",id,*next,*prompt));
    const auto fresh=review.issue(1,"project",id,*prompt);
    check(fresh.has_value());
    check(!review.issue(1,"project","bad",*prompt));
    check(!review.matches(1,"project",id,*fresh,*prompt));
    std::cout<<"MARKUP agent review: "<<count<<" checks passed\n";
}
