// Private WKWebView for an already verified SDK body and a native-approved
// preview grant. It is not a loader, signature verifier or OS sandbox.
#pragma once
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#import "StudioWindowPresence.h"
#include "apps/studio-native/StudioHost.h"
#include "apps/studio-native/StudioPreviewPackagePage.h"

@interface StudioPreviewPackageWindow : NSObject <NSWindowDelegate, WKNavigationDelegate, WKScriptMessageHandler, WKURLSchemeHandler> {
    aiverse::studio::StudioHost* host_;
    NSWindow* window_;
    WKWebView* web_;
    NSData* page_;
    BOOL reserved_,initialNavigation_,closed_;
}
- (instancetype)initWithHost:(aiverse::studio::StudioHost*)host
                       grant:(const aiverse::studio::StudioPreviewPackageScopes::Grant&)grant
                        body:(const std::string&)body;
- (void)show;
- (void)close;
- (BOOL)closed;
@end

@implementation StudioPreviewPackageWindow
- (instancetype)initWithHost:(aiverse::studio::StudioHost*)host
                       grant:(const aiverse::studio::StudioPreviewPackageScopes::Grant&)grant
                        body:(const std::string&)body {
    if(!(self=[super init]))return nil;
    host_=host;
    // The host's fixed document prefix precedes all package markup. No
    // local-file scheme, persistent browser profile or main-shell scripts.
    const auto page=aiverse::studio::previewPackagePage(body);
    page_=[NSData dataWithBytes:page.data() length:page.size()];
    WKWebViewConfiguration* configuration=[WKWebViewConfiguration new];
    configuration.websiteDataStore=[WKWebsiteDataStore nonPersistentDataStore];
    configuration.processPool=[WKProcessPool new];
    configuration.preferences.javaScriptCanOpenWindowsAutomatically=NO;
    [configuration setURLSchemeHandler:self forURLScheme:@"aiverse-preview-package"];
    // Expose only immutable grant metadata, never the project root/owner.
    const auto source=aiverse::studio::previewPackageGrantScript(grant);
    NSString* script=[[NSString alloc] initWithBytes:source.data() length:source.size() encoding:NSUTF8StringEncoding];
    if(!script)throw std::runtime_error("Invalid package preview grant encoding");
    [configuration.userContentController addUserScript:[[WKUserScript alloc] initWithSource:script
        injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
    window_=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,640,520)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    window_.releasedWhenClosed=NO;
    window_.title=[NSString stringWithUTF8String:grant.package.c_str()] ?: @"SDK Preview";
    window_.delegate=self;
    web_=[[WKWebView alloc] initWithFrame:window_.contentView.bounds configuration:configuration];
    web_.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    web_.navigationDelegate=self;
    // No WKUIDelegate: no Studio native open panel / popup handlers.
    try{
        const auto identity=reinterpret_cast<std::uintptr_t>((__bridge void*)web_);
        host_->reservePreviewPackageView(identity);reserved_=YES;
        host_->authorizePreviewPackageView(identity,grant);
        [configuration.userContentController addScriptMessageHandler:self name:@"aiverse"];
        [window_.contentView addSubview:web_];
    }catch(...){[self close];throw;}
    return self;
}
- (BOOL)closed{return closed_;}
- (void)show {
    if(closed_)return;
    [window_ center];studioPresentWindow(window_);
    [web_ loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"aiverse-preview-package://panel/index.html"]]];
}
- (void)detach {
    if(closed_)return;
    closed_=YES;
    auto* host=host_;host_=nullptr;
    WKWebView* web=web_;
    const auto identity=reinterpret_cast<std::uintptr_t>((__bridge void*)web);
    // Disconnect before forgetting the native identity. No stale message
    // can subsequently be routed as a trusted Studio shell request.
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aiverse"];
    [web stopLoading];web.navigationDelegate=nil;
    [web removeFromSuperview];web_=nil;page_=nil;
    if(reserved_&&host){
        reserved_=NO;
        try{host->forgetDestroyedPreviewPackageView(identity);}
        catch(const std::exception& e){NSLog(@"Package preview retirement: %s",e.what());}
    }
}
- (void)close {
    [self detach];
    window_.delegate=nil;
    [window_ close];window_=nil;
}
- (void)windowWillClose:(NSNotification*)note {
    (void)note;[self detach];window_.delegate=nil;window_=nil;
}
- (void)webView:(WKWebView*)webView decidePolicyForNavigationAction:(WKNavigationAction*)action
 decisionHandler:(void (^)(WKNavigationActionPolicy))done {
    if(!closed_&&webView==web_&&!initialNavigation_&&action.targetFrame.mainFrame&&
       [action.request.URL.absoluteString isEqualToString:@"aiverse-preview-package://panel/index.html"]){
        initialNavigation_=YES;done(WKNavigationActionPolicyAllow);return;
    }
    done(WKNavigationActionPolicyCancel);
}
- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView {
    if(webView==web_)[self close];
}
- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task {
    if(closed_||webView!=web_||!page_||
       ![task.request.URL.absoluteString isEqualToString:@"aiverse-preview-package://panel/index.html"]){
        [task didFailWithError:[NSError errorWithDomain:@"AiversePreviewPackage" code:1 userInfo:nil]];return;
    }
    NSURLResponse* response=[[NSURLResponse alloc] initWithURL:task.request.URL MIMEType:@"text/html"
        expectedContentLength:page_.length textEncodingName:@"utf-8"];
    [task didReceiveResponse:response];[task didReceiveData:page_];[task didFinish];
}
- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task {(void)webView;(void)task;}
- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message {
    (void)controller;
    if(closed_||!host_||message.webView!=web_||!message.frameInfo.mainFrame||
       ![message.name isEqualToString:@"aiverse"]||
       ![message.frameInfo.request.URL.absoluteString isEqualToString:@"aiverse-preview-package://panel/index.html"]||
       ![NSJSONSerialization isValidJSONObject:message.body])return;
    NSData* data=[NSJSONSerialization dataWithJSONObject:message.body options:0 error:nil];
    if(!data||data.length>1024*1024)return;
    WKWebView* target=web_;
    host_->handlePackagePreviewMessage(std::string((const char*)data.bytes,data.length),
        reinterpret_cast<std::uintptr_t>((__bridge void*)target),[target](const aiverse::Json& reply){
            const auto code="window.__aiverseReceive && window.__aiverseReceive("+reply.dump(-1)+");";
            NSString* js=[[NSString alloc] initWithBytes:code.data() length:code.size() encoding:NSUTF8StringEncoding];
            if(js)[target evaluateJavaScript:js completionHandler:nil];
        },target.window.isKeyWindow&&[target.window.firstResponder isKindOfClass:[NSView class]]&&
           [(NSView*)target.window.firstResponder isDescendantOf:target]);
}
@end
