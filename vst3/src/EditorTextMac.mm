/* SPDX-License-Identifier: GPL-3.0-only */
#include "EditorText.h"
#import <AppKit/AppKit.h>

@interface StimmverkTextDelegate : NSObject<NSTextViewDelegate> {
@public
    void* callbackContext;
    void (*callbackFunction)(void*, int);
    int replacedRow;
    voice::PhonemeRowFlags (*rowFlags)(void*);
}
@end

@interface StimmverkTextView : NSTextView {
@public
    void* lineClickContext;
    void (*lineClickFunction)(void*, int);
    void* convertContext;
    void (*convertFunction)(void*, int);
}
@end
@implementation StimmverkTextView
- (NSMenu*)menuForEvent:(NSEvent*)event {
    NSMenu* menu=[[[super menuForEvent:event] copy] autorelease];
    if(!menu) menu=[[[NSMenu alloc] init] autorelease];
    NSPoint point=[self convertPoint:[event locationInWindow] fromView:nil];
    NSUInteger index=[self characterIndexForInsertionAtPoint:point];
    if(index!=NSNotFound && convertFunction) {
        NSString* value=[self string]; int line=0;
        for(NSUInteger i=0;i<MIN(index,value.length);++i) if([value characterAtIndex:i]=='\n') ++line;
        [menu addItem:[NSMenuItem separatorItem]];
        NSMenuItem* item=[menu addItemWithTitle:@"Convert line to phonemes" action:@selector(convertLine:) keyEquivalent:@""];
        [item setTarget:self]; [item setRepresentedObject:@(line)];
    }
    return menu;
}
- (void)convertLine:(id)sender {
    if(convertFunction) convertFunction(convertContext,[[sender representedObject] intValue]);
}
- (void)mouseDown:(NSEvent*)event {
    NSPoint point=[self convertPoint:[event locationInWindow] fromView:nil];
    NSUInteger index=[self characterIndexForInsertionAtPoint:point];
    NSString* value=[self string];NSUInteger length=[value length];
    int line=0;
    if(index!=NSNotFound)for(NSUInteger i=0;i<MIN(index,length);++i)if([value characterAtIndex:i]=='\n')++line;
    [super mouseDown:event];
    if(index!=NSNotFound && lineClickFunction)lineClickFunction(lineClickContext,line);
}
@end
@implementation StimmverkTextDelegate
- (BOOL)textView:(NSTextView*)view shouldChangeTextInRange:(NSRange)range replacementString:(NSString*)replacement {
    replacedRow=-1;
    if(range.length && replacement.length) {
        NSString* value=view.string;
        NSRange line=[value lineRangeForRange:NSMakeRange(range.location,0)];
        NSUInteger end=NSMaxRange(line);
        if(end>line.location && [value characterAtIndex:end-1]=='\n')--end;
        if(range.location==line.location && NSMaxRange(range)>=end) {
            replacedRow=0;
            for(NSUInteger i=0;i<line.location;++i)if([value characterAtIndex:i]=='\n')++replacedRow;
        }
    }
    if(replacement.length) {
        NSString* before=[view.string substringToIndex:range.location];
        NSString* after=[view.string substringFromIndex:NSMaxRange(range)];
        NSString* lf=[[replacement stringByReplacingOccurrencesOfString:@"\r\n" withString:@"\n"]
                                  stringByReplacingOccurrencesOfString:@"\r" withString:@"\n"];
        auto limited=voice::boundedLyricInsertion(before.UTF8String,lf.UTF8String,after.UTF8String,
                                                   rowFlags(callbackContext),replacedRow);
        if(limited!=replacement.UTF8String) {
            if(!limited.empty()) {
                NSString* accepted=[NSString stringWithUTF8String:limited.c_str()];
                [view insertText:accepted replacementRange:range];
            }
            return NO;
        }
    }
    return YES;
}
- (void)textDidChange:(NSNotification*)notification {
    (void)notification;
    if(callbackFunction)callbackFunction(callbackContext,replacedRow);
    replacedRow=-1;
}
@end

namespace voice {
namespace {
class MacText final:public EditorText {
    NSScrollView* scroll=nil; StimmverkTextView* text=nil;
    StimmverkTextDelegate* delegate=nil;
    std::function<void(int)> changed;
    std::function<void(int)> lineClicked;
    std::function<void(int)> convert;
    bool updating=false;
public:
    MacText(void* parent,layout::Rect r) {
        NSView* container=(NSView*)parent;if(!container)return;
        CGFloat y=[container isFlipped] ? r.y : container.bounds.size.height-r.y-r.height;
        scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(r.x,y,r.width,r.height)];
        text=[[StimmverkTextView alloc] initWithFrame:NSMakeRect(0,0,r.width,r.height)];
        text->lineClickContext=this;
        text->lineClickFunction=[](void* context,int line){auto* self=static_cast<MacText*>(context);if(self->lineClicked)self->lineClicked(line);};
        text->convertContext=this;
        text->convertFunction=[](void* context,int line){auto* self=static_cast<MacText*>(context);if(self->convert)self->convert(line);};
        delegate=[[StimmverkTextDelegate alloc] init];delegate->callbackContext=this;delegate->replacedRow=-1;
        delegate->callbackFunction=[](void* context,int row){auto* self=static_cast<MacText*>(context);if(!self->updating && self->changed)self->changed(row);};
        delegate->rowFlags=[](void* context){
            auto* self=static_cast<MacText*>(context);
            return self->phonemeRowFlags ? self->phonemeRowFlags() : PhonemeRowFlags{};
        };
        [text setDelegate:delegate];
        [text setFont:[NSFont systemFontOfSize:15]];[text setEditable:YES];[text setSelectable:YES];
        [text setBackgroundColor:[NSColor colorWithRed:0.97 green:0.96 blue:0.93 alpha:1]];
        [text setVerticallyResizable:YES];[text setHorizontallyResizable:NO];
        [[text textContainer] setWidthTracksTextView:YES];
        [scroll setHasVerticalScroller:YES];[scroll setDocumentView:text];[container addSubview:scroll];
    }
    ~MacText() override {[text setDelegate:nil];[scroll removeFromSuperview];[text release];[scroll release];[delegate release];}
    bool valid()const override{return text!=nil;}
    void setChangeCallback(std::function<void(int)> callback)override {changed=std::move(callback);}
    void setLineClickCallback(std::function<void(int)> callback)override {lineClicked=std::move(callback);}
    void setConvertCallback(std::function<void(int)> callback)override {convert=std::move(callback);}
    std::string value()const override {const char* s=[[text string] UTF8String];return s?std::string(s):std::string();}
    void setValue(const std::string& v)override {NSRange range=[text selectedRange];NSString* s=[[NSString alloc] initWithBytes:v.data() length:v.size() encoding:NSUTF8StringEncoding];if(s){updating=true;[text setString:s];updating=false;NSUInteger len=[[text string] length];if(range.location<=len)[text setSelectedRange:NSMakeRange(range.location,MIN(range.length,len-range.location))];[s release];}}
    bool hasFocus()const override{return [[text window] firstResponder]==text;}
    void setVisible(bool visible)override {[scroll setHidden:!visible];}
    void selectWord(int line,unsigned first,unsigned last)override {NSString* s=[text string];NSUInteger base=0,len=[s length];for(int row=0;row<line && base<len;++row){NSRange r=[s rangeOfString:@"\n" options:0 range:NSMakeRange(base,len-base)];if(r.location==NSNotFound)return;base=r.location+1;}if(base+last<=len && first<=last)[text setSelectedRange:NSMakeRange(base+first,last-first)];}
    void clearSelection()override {NSRange r=[text selectedRange];[text setSelectedRange:NSMakeRange(r.location,0)];}
};
}
std::unique_ptr<EditorText> createEditorText(void* p,layout::Rect r){return std::make_unique<MacText>(p,r);}
}
