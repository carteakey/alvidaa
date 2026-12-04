/* Desktop demonstration of the production C/GLES scene. No TV connection or
 * application dispatch. Cocoa supplies the window and desktop keyboard only. */
#define main arcglass_capture_cli_main
#include "preview-native-home.c"
#undef main
#import <Cocoa/Cocoa.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>

static ag_home_catalog demo_catalog;
static ag_home_scene demo_scene;
static ag_home_renderer *demo_renderer;
static struct preparation_counts demo_prepared;
static unsigned char *demo_bottom, *demo_top;
static uint64_t demo_epoch, demo_last_input;
static unsigned demo_frames, demo_keys, demo_tour_step;
static bool demo_tour, demo_verify;
static NSString *demo_captures;
static NSString *demo_video_path;
static AVAssetWriter *demo_video_writer;
static AVAssetWriterInput *demo_video_input;
static AVAssetWriterInputPixelBufferAdaptor *demo_video_adaptor;
static unsigned demo_video_frames;
static bool demo_video_finishing;

static void demo_video_begin(void) {
    if(!demo_video_path)return;
    if(!demo_verify || !demo_video_path.isAbsolutePath ||
       [[NSFileManager defaultManager]fileExistsAtPath:demo_video_path])
        fatal("Video requires a new absolute output path and --verify-tour");
    NSError *error=nil;
    demo_video_writer=[[AVAssetWriter alloc]initWithURL:[NSURL fileURLWithPath:demo_video_path]
        fileType:AVFileTypeMPEG4 error:&error];
    if(!demo_video_writer)fatal(error.localizedDescription.UTF8String);
    NSDictionary *settings=@{AVVideoCodecKey:AVVideoCodecTypeH264,
        AVVideoWidthKey:@(PREVIEW_WIDTH),AVVideoHeightKey:@(PREVIEW_HEIGHT),
        AVVideoCompressionPropertiesKey:@{AVVideoAverageBitRateKey:@6000000,
            AVVideoMaxKeyFrameIntervalKey:@60}};
    demo_video_input=[AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
    demo_video_input.expectsMediaDataInRealTime=YES;
    demo_video_adaptor=[AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:demo_video_input
        sourcePixelBufferAttributes:@{(NSString *)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_32BGRA),
            (NSString *)kCVPixelBufferWidthKey:@(PREVIEW_WIDTH),
            (NSString *)kCVPixelBufferHeightKey:@(PREVIEW_HEIGHT)}];
    if(![demo_video_writer canAddInput:demo_video_input])fatal("Native demo video input unavailable");
    [demo_video_writer addInput:demo_video_input];
    if(![demo_video_writer startWriting])fatal(demo_video_writer.error.localizedDescription.UTF8String);
    [demo_video_writer startSessionAtSourceTime:kCMTimeZero];
}

static void demo_video_frame(uint64_t at) {
    if(!demo_video_writer || !demo_video_input.readyForMoreMediaData)return;
    CVPixelBufferRef pixels=NULL;
    if(!demo_video_adaptor.pixelBufferPool ||
       CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault,demo_video_adaptor.pixelBufferPool,&pixels)!=kCVReturnSuccess ||
       !pixels)fatal("Native demo video pixel allocation failed");
    if(CVPixelBufferLockBaseAddress(pixels,0)!=kCVReturnSuccess)fatal("Native demo video pixel lock failed");
    unsigned char *base=CVPixelBufferGetBaseAddress(pixels);
    size_t pitch=CVPixelBufferGetBytesPerRow(pixels);
    if(!base || pitch<PREVIEW_WIDTH*4)fatal("Native demo video pixel stride failed");
    for(unsigned y=0;y<PREVIEW_HEIGHT;y++)for(unsigned x=0;x<PREVIEW_WIDTH;x++) {
        const unsigned char *src=demo_top+(y*PREVIEW_WIDTH+x)*4;
        unsigned char *dst=base+y*pitch+x*4;
        dst[0]=src[2];dst[1]=src[1];dst[2]=src[0];dst[3]=src[3];
    }
    CVPixelBufferUnlockBaseAddress(pixels,0);
    BOOL added=[demo_video_adaptor appendPixelBuffer:pixels withPresentationTime:CMTimeMake((int64_t)at,1000)];
    CVPixelBufferRelease(pixels);
    if(!added)fatal(demo_video_writer.error.localizedDescription.UTF8String);
    demo_video_frames++;
}

static uint64_t demo_now(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u-demo_epoch;
}

@interface ArcGlassView : NSView
@property(nonatomic, strong) NSImage *renderedImage;
@end

@implementation ArcGlassView
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)isOpaque { return YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    [[NSColor blackColor] setFill]; NSRectFill(self.bounds);
    [self.renderedImage drawInRect:self.bounds fromRect:NSZeroRect
        operation:NSCompositingOperationCopy fraction:1 respectFlipped:YES hints:nil];
}
- (void)keyDown:(NSEvent *)event {
    ag_home_scene_key key; bool known=true;
    switch(event.keyCode) {
        case 123:key=AG_HOME_KEY_LEFT;break;
        case 124:key=AG_HOME_KEY_RIGHT;break;
        case 125:key=AG_HOME_KEY_DOWN;break;
        case 126:key=AG_HOME_KEY_UP;break;
        case 36:case 76:key=AG_HOME_KEY_OK;break;
        case 53:key=AG_HOME_KEY_BACK;break;
        case 115:key=AG_HOME_KEY_HOME;break;
        case 49:
            if(!demo_scene.reordering && demo_scene.area==AG_HOME_AREA_DOCK)
                if(!ag_home_scene_reorder_begin(&demo_scene,demo_now()))fatal("Desktop dock edit rejected");
            demo_keys++;demo_last_input=demo_now();return;
        default:known=false;break;
    }
    if(!known){[super keyDown:event];return;}
    if(key==AG_HOME_KEY_BACK && demo_scene.area==AG_HOME_AREA_DOCK && !demo_scene.reordering) {
        [NSApp terminate:nil];return;
    }
    ag_home_scene_intent intent;
    if(!ag_home_scene_input(&demo_scene,key,demo_now(),&intent))fatal("Desktop scene input rejected");
    demo_keys++; demo_last_input=demo_now();
    if(intent.kind!=AG_HOME_INTENT_NONE) {
        self.window.title=[NSString stringWithFormat:@"ArcGlass desktop demo · %@ selected · arrows navigate · Esc exits",
            @(intent_name(intent.kind))];
    }
    printf("{\"event\":\"desktop-key\",\"keyCode\":%u,\"area\":%u,\"index\":%u,\"editing\":%s}\n",
        event.keyCode,(unsigned)demo_scene.area,demo_scene.index,demo_scene.reordering?"true":"false");
}
@end

@interface ArcGlassDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(nonatomic, strong) NSWindow *window;
@property(nonatomic, strong) ArcGlassView *view;
@property(nonatomic, strong) NSTimer *timer;
@property(nonatomic) int minute;
- (void)tick:(NSTimer *)timer;
@end

static void demo_capture(NSString *name) {
    if(!demo_captures)return;
    NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
        pixelsWide:PREVIEW_WIDTH pixelsHigh:PREVIEW_HEIGHT bitsPerSample:8
        samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:PREVIEW_WIDTH*4 bitsPerPixel:32];
    memcpy(rep.bitmapData,demo_top,PREVIEW_WIDTH*PREVIEW_HEIGHT*4);
    NSData *png=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    NSError *error=nil;
    if(![png writeToFile:[demo_captures stringByAppendingPathComponent:name]
        options:NSDataWritingWithoutOverwriting error:&error])fatal(error.localizedDescription.UTF8String);
}

@implementation ArcGlassDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,1152,648)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    self.window.title=@"ArcGlass desktop demo · arrows navigate · Return selects · Space edits dock · Esc exits";
    self.window.contentAspectRatio=NSMakeSize(16,9);
    self.window.minSize=NSMakeSize(640,380);
    self.window.delegate=self;
    self.view=[[ArcGlassView alloc] initWithFrame:NSMakeRect(0,0,1152,648)];
    self.window.contentView=self.view;
    [self.window center];[self.window makeKeyAndOrderFront:nil];
    [self.window makeFirstResponder:self.view];
    [NSApp activateIgnoringOtherApps:YES];
    self.minute=-1;
    demo_video_begin();
    self.timer=[NSTimer scheduledTimerWithTimeInterval:1.0/60.0 target:self
        selector:@selector(tick:) userInfo:nil repeats:YES];
    [self tick:self.timer];
    printf("{\"event\":\"desktop-window-ready\",\"visible\":%s,\"width\":1920,\"height\":1080,\"tvConnected\":false}\n",self.window.visible?"true":"false");
}
- (void)tick:(NSTimer *)timer {
    (void)timer; uint64_t at=demo_now();
    static const struct { unsigned ms; unsigned short code; const char *capture; } tour[]={
        {450,0,"01-home.png"},{900,124,NULL},{1350,0,"02-focused.png"},
        {1700,123,NULL},{2000,125,NULL},{2750,0,"03-all-apps.png"},
        {3100,125,NULL},{3450,124,NULL},{4150,0,"04-grid-navigation.png"},
        {4500,126,NULL},{4800,126,NULL},{5100,123,NULL},{5650,0,"05-home-return.png"},
        {6000,49,NULL},{6350,124,NULL},{6700,36,NULL},{7350,0,"06-dock-reordered.png"}
    };
    if(demo_tour && demo_tour_step<sizeof(tour)/sizeof(tour[0]) && at>=tour[demo_tour_step].ms) {
        if(tour[demo_tour_step].code) {
            NSEvent *event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                modifierFlags:0 timestamp:at/1000.0 windowNumber:self.window.windowNumber
                context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO
                keyCode:tour[demo_tour_step].code];
            [self.window sendEvent:event];
        } else demo_capture(@(tour[demo_tour_step].capture));
        demo_tour_step++;
    }
    /* Input uses its own monotonic sample; never render at an older timestamp. */
    at=demo_now();
    if(demo_tour && demo_verify && at>=8100) {
        if(demo_tour_step!=sizeof(tour)/sizeof(tour[0]) || demo_keys!=11 || demo_frames<20 ||
            demo_scene.area!=AG_HOME_AREA_DOCK || demo_scene.reordering ||
            demo_scene.favorite_order[0]!=1 || demo_scene.favorite_order[1]!=0)
            fatal("Desktop tour did not complete navigation and dock reordering");
        printf("{\"event\":\"desktop-tour-complete\",\"keys\":%u,\"frames\":%u,\"contextGeneration\":1,\"textureUploads\":%llu,\"warmUploads\":0,\"tvConnected\":false}\n",
            demo_keys,demo_frames,(unsigned long long)demo_prepared.texture_uploads);
        [NSApp terminate:nil];return;
    }
    time_t now=time(NULL);struct tm local;if(!localtime_r(&now,&local))fatal("Desktop clock unavailable");
    if(demo_frames && at>demo_last_input+550 && self.minute==local.tm_min){demo_video_frame(at);return;}
    ag_home_quad quads[AG_HOME_MAX_QUADS];size_t count=0;char error[1400];
    if(!ag_home_scene_build(&demo_scene,&demo_catalog.assets,local.tm_hour,local.tm_min,at,quads,AG_HOME_MAX_QUADS,&count))fatal("Desktop scene build failed");
    if(!ag_home_renderer_draw(demo_renderer,PREVIEW_WIDTH,PREVIEW_HEIGHT,quads,count,error,sizeof(error)))fatal(error);
    check_warm_counts(&demo_prepared);
    host.read_pixels(0,0,PREVIEW_WIDTH,PREVIEW_HEIGHT,GL_RGBA,GL_UNSIGNED_BYTE,demo_bottom);
    if(host.gl_error()!=GL_NO_ERROR)fatal("Desktop frame readback failed");
    for(unsigned row=0;row<PREVIEW_HEIGHT;row++)memcpy(demo_top+row*PREVIEW_WIDTH*4,
        demo_bottom+(PREVIEW_HEIGHT-1-row)*PREVIEW_WIDTH*4,PREVIEW_WIDTH*4);
    NSData *data=[NSData dataWithBytes:demo_top length:PREVIEW_WIDTH*PREVIEW_HEIGHT*4];
    CGDataProviderRef provider=CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGColorSpaceRef color=CGColorSpaceCreateDeviceRGB();
    CGImageRef cg=CGImageCreate(PREVIEW_WIDTH,PREVIEW_HEIGHT,8,32,PREVIEW_WIDTH*4,color,
        kCGBitmapByteOrder32Big|kCGImageAlphaPremultipliedLast,provider,NULL,NO,kCGRenderingIntentDefault);
    self.view.renderedImage=[[NSImage alloc] initWithCGImage:cg size:NSMakeSize(PREVIEW_WIDTH,PREVIEW_HEIGHT)];
    CGImageRelease(cg);CGColorSpaceRelease(color);CGDataProviderRelease(provider);
    [self.view setNeedsDisplay:YES];demo_frames++;self.minute=local.tm_min;
    demo_video_frame(at);
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender { (void)sender;return YES; }
- (void)windowWillClose:(NSNotification *)notification { (void)notification;[NSApp terminate:nil]; }
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    (void)sender;[self.timer invalidate];self.timer=nil;
    if(demo_renderer){ag_home_renderer_destroy(demo_renderer);demo_renderer=NULL;}
    free(demo_bottom);free(demo_top);demo_bottom=demo_top=NULL;
    if(demo_video_writer && !demo_video_finishing) {
        demo_video_finishing=true;
        [demo_video_input markAsFinished];
        [demo_video_writer finishWritingWithCompletionHandler:^{
            dispatch_async(dispatch_get_main_queue(),^{
                if(demo_video_writer.status!=AVAssetWriterStatusCompleted || demo_video_frames<20)
                    fatal("Native demo video did not finish");
                printf("{\"event\":\"desktop-video-complete\",\"frames\":%u,\"width\":1920,\"height\":1080,\"tvConnected\":false}\n",demo_video_frames);
                [NSApp replyToApplicationShouldTerminate:YES];
            });
        }];
        return NSTerminateLater;
    }
    return NSTerminateNow;
}
@end

int main(int argc,char **argv) { @autoreleasepool {
    setvbuf(stdout,NULL,_IONBF,0);
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--tour"))demo_tour=true;
        else if(!strcmp(argv[i],"--verify-tour")){demo_tour=true;demo_verify=true;}
        else if(!strcmp(argv[i],"--captures")&&i+1<argc)demo_captures=@(argv[++i]);
        else if(!strcmp(argv[i],"--video")&&i+1<argc)demo_video_path=@(argv[++i]);
        else fatal("Desktop demo argument rejected");
    }
    if(demo_captures){BOOL directory=NO;NSError *error=nil;NSArray *entries=[[NSFileManager defaultManager]contentsOfDirectoryAtPath:demo_captures error:&error];if(![[NSFileManager defaultManager]fileExistsAtPath:demo_captures isDirectory:&directory]||!directory||!entries||entries.count)fatal("Capture directory must exist and be empty");}
    NSString *assets=[[NSBundle mainBundle].resourcePath stringByAppendingPathComponent:@"Home"];
    NSString *angle=[[NSBundle mainBundle]objectForInfoDictionaryKey:@"ArcGlassANGLEDirectory"];
    if(!assets||!angle)fatal("Run the prepared ArcGlass Demo application bundle");
    struct scene scene={0};read_catalog(&scene,&demo_catalog,assets.fileSystemRepresentation,"catalog.txt");
    open_host(angle.fileSystemRepresentation);char error[1400];
    demo_renderer=ag_home_renderer_prepare(resolve_measured_gl,&host,scene.textures,scene.texture_count,error,sizeof(error));
    if(!demo_renderer)fatal(error);
    for(size_t i=0;i<scene.texture_count;i++)free((void *)scene.textures[i].rgba);
    demo_prepared=preparation;
    demo_epoch=demo_now();
    if(!ag_home_scene_init(&demo_scene,demo_catalog.assets.revision,0))fatal("Desktop scene initialization failed");
    demo_bottom=malloc(PREVIEW_WIDTH*PREVIEW_HEIGHT*4);demo_top=malloc(PREVIEW_WIDTH*PREVIEW_HEIGHT*4);
    if(!demo_bottom||!demo_top)fatal("Desktop frame allocation failed");
    NSApplication *application=[NSApplication sharedApplication];
    [application setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSMenu *menu=[[NSMenu alloc]init];NSMenuItem *appItem=[[NSMenuItem alloc]init];[menu addItem:appItem];
    NSMenu *appMenu=[[NSMenu alloc]init];[appMenu addItemWithTitle:@"Quit ArcGlass Demo" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu=appMenu;application.mainMenu=menu;
    ArcGlassDelegate *delegate=[[ArcGlassDelegate alloc]init];application.delegate=delegate;
    [application run];
    return 0;
} }
