// ArchViz for iPad: the very ArchViz of the PC (src/archviz, same sources: steps Build / Furnish / Light / Render, the
// plan and the 3D view, the library) in a full-screen CAMetalLayer, drawn by the Lit renderer of the WZX engine through
// Diligent on MoltenVK (Vulkan translated to Metal), as BrickIt iPad. HQ only: no ray tracing on the iPad.
// This file is the iOS shell, as ArchAppWin.cpp is the Windows one: window, device, display loop, raw touches
// (turned into the mouse of the shared code by ArchTouch.cpp).
// The files of the user are in Documents/ArchViz, visible in Files › On My iPad › ArchViz › ArchViz: the building
// (last.archviz.json), the renders (renders/), the settings, and the furniture (models/<asset>/asset.json, copied there).
#include "ArchApp.h"
#include "GfxLit.h"
#include "Platform.h"
#include "imgui.h"

#include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"

#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include <memory>
#include <string>
#include <unistd.h>

using namespace Diligent;

// the view takes the keys of the software keyboard (UIKeyInput) while a text field of the UI has the focus
@interface AVView : UIView <UIKeyInput>
@property(nonatomic) UITextAutocorrectionType autocorrectionType;
@property(nonatomic) UITextAutocapitalizationType autocapitalizationType;
@property(nonatomic) UITextSpellCheckingType spellCheckingType;
@property(nonatomic) UIKeyboardType keyboardType;
@end

@implementation AVView
+ (Class)layerClass {
    return [CAMetalLayer class];
}
- (BOOL)canBecomeFirstResponder { return YES; }
- (BOOL)hasText { return YES; }
- (void)insertText:(NSString*)text {
    ImGuiIO& io = ImGui::GetIO();
    if ([text isEqualToString:@"\n"]) { io.AddKeyEvent(ImGuiKey_Enter, true); io.AddKeyEvent(ImGuiKey_Enter, false); return; }
    io.AddInputCharactersUTF8(text.UTF8String);
}
- (void)deleteBackward {
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Backspace, true);
    io.AddKeyEvent(ImGuiKey_Backspace, false);
}
@end

@interface AVViewController : UIViewController
@end

@implementation AVViewController {
    std::unique_ptr<archviz::ArchApp> _app;
    CADisplayLink* _displayLink;
    BOOL _ready;
}

- (void)loadView {
    AVView* view = [[AVView alloc] initWithFrame:[UIScreen mainScreen].bounds];
    view.contentScaleFactor = [UIScreen mainScreen].nativeScale;
    view.multipleTouchEnabled = YES;
    self.view = view;
}

- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }

// The PC keeps assets/ and shaders/ next to ArchViz.exe. The bundle is read only: the app folder is
// Application Support/ArchViz/app, assets/ and shaders/ links to the bundle in it.
- (NSString*)prepareAppFolder {
    NSFileManager* fm = [NSFileManager defaultManager];
    NSURL* support = [fm URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
    NSString* app = [[support.path stringByAppendingPathComponent:@"ArchViz"] stringByAppendingPathComponent:@"app"];
    [fm createDirectoryAtPath:app withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* res = [[NSBundle mainBundle] resourcePath];
    for (NSString* name in @[ @"assets", @"shaders" ]) {
        NSString* link = [app stringByAppendingPathComponent:name];
        [fm removeItemAtPath:link error:nil];   // the bundle path changes with every install
        [fm createSymbolicLinkAtPath:link withDestinationPath:[res stringByAppendingPathComponent:name] error:nil];
    }
    return app;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    CAMetalLayer* layer = (CAMetalLayer*)self.view.layer;
    const CGFloat scale = self.view.contentScaleFactor;
    layer.contentsScale = scale;

    NSString* appDir = [self prepareAppFolder];
    chdir(appDir.fileSystemRepresentation);
    // the user's data: Documents (dataDir()/ArchViz = Files › ArchViz › ArchViz), the models folder ready to fill
    NSString* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    [[NSFileManager defaultManager] createDirectoryAtPath:[docs stringByAppendingPathComponent:@"ArchViz/models"]
                              withIntermediateDirectories:YES attributes:nil error:nil];
    brickit::plat::setDataDir(brickit::plat::fromUtf8(docs.UTF8String));

    IEngineFactoryVk* factory = GetEngineFactoryVk();
    EngineVkCreateInfo ci;
    ci.Features.ShaderResourceRuntimeArrays = DEVICE_FEATURE_STATE_OPTIONAL;
    ci.DynamicHeapSize = 64 << 20;
    ci.DynamicHeapPageSize = 2 << 20;
    RefCntAutoPtr<IRenderDevice> device;
    RefCntAutoPtr<IDeviceContext> context;
    factory->CreateDeviceAndContextsVk(ci, &device, &context);
    if (!device) { [self showError:@"No Vulkan device (MoltenVK)."]; return; }
    SwapChainDesc sc;
    sc.ColorBufferFormat = TEX_FORMAT_BGRA8_UNORM;   // the post pass writes sRGB values itself
    sc.DepthBufferFormat = TEX_FORMAT_UNKNOWN;       // the Lit renderer has its own MSAA depth
    RefCntAutoPtr<ISwapChain> swapChain;
    IOSNativeWindow window{(__bridge void*)layer};
    factory->CreateSwapChainVk(device, context, sc, window, &swapChain);
    if (!swapChain) { [self showError:@"Cannot create the swap chain."]; return; }

    std::string err;
    const std::string dir = appDir.UTF8String;
    auto renderer = std::make_unique<brickit::GfxRendererLit>();
    if (!renderer->init(device, context, factory, swapChain, 0, 0, sc.ColorBufferFormat, dir + "/shaders", &err)) {
        [self showError:[NSString stringWithUTF8String:("Lit: " + err).c_str()]];
        return;
    }
    // the UI at the scale of the screen (2 on the iPad Pro), as the DPI scale of the PC
    auto gui = std::make_unique<brickit::GfxGuiLit>();
    if (!gui->init(*renderer, (float)scale, dir + "/assets/fonts", &err)) {
        [self showError:[NSString stringWithUTF8String:("ImGui: " + err).c_str()]];
        return;
    }
    ImGui::GetIO().AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    archviz::Options opt;
    opt.ipad = true;   // touch, HQ only, the buttons of the keys (Done, Delete)
    _app = std::make_unique<archviz::ArchApp>();
    if (!_app->initCommon(opt, std::move(renderer), std::move(gui), brickit::plat::fromUtf8(dir), (float)scale)) {
        [self showError:@"ArchViz could not start."];
        _app.reset();
        return;
    }
    _ready = YES;
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(drawFrame:)];
    [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSDefaultRunLoopMode];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(willResignActive:)
                                                 name:UIApplicationWillResignActiveNotification object:nil];
}

// iOS may end the app at any time once it is in the background: the building and the settings, as on PC exit
- (void)willResignActive:(NSNotification*)n {
    if (_app) _app->saveSession();
}

- (void)showError:(NSString*)text {
    UILabel* label = [[UILabel alloc] initWithFrame:CGRectInset(self.view.bounds, 40, 40)];
    label.text = text;
    label.numberOfLines = 0;
    label.textColor = [UIColor whiteColor];
    self.view.backgroundColor = [UIColor blackColor];
    [self.view addSubview:label];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    if (!_app) return;
    CGSize s = self.view.bounds.size;
    CGFloat k = self.view.contentScaleFactor;
    _app->resize((uint32_t)(s.width * k), (uint32_t)(s.height * k));
}

// --------------------------------------------------------------------------- fingers and Pencil -> ArchApp

- (CGPoint)pixels:(UITouch*)t {
    CGPoint p = [t locationInView:self.view];
    CGFloat k = self.view.contentScaleFactor;
    return CGPointMake(p.x * k, p.y * k);
}

static uint64_t touchId(UITouch* t) { return (uint64_t)(uintptr_t)(__bridge void*)t; }

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_ready) return;
    for (UITouch* t in touches) {
        const CGPoint p = [self pixels:t];
        _app->touchBegan(touchId(t), (float)p.x, (float)p.y, t.type == UITouchTypePencil);
    }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_ready) return;
    for (UITouch* t in touches) {
        const CGPoint p = [self pixels:t];
        _app->touchMoved(touchId(t), (float)p.x, (float)p.y);
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_ready) return;
    for (UITouch* t in touches) {
        const CGPoint p = [self pixels:t];
        _app->touchEnded(touchId(t), (float)p.x, (float)p.y, false);
    }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_ready) return;
    for (UITouch* t in touches) {
        const CGPoint p = [self pixels:t];
        _app->touchEnded(touchId(t), (float)p.x, (float)p.y, true);
    }
}

// --------------------------------------------------------------------------- frame

- (void)drawFrame:(CADisplayLink*)link {
    if (!_ready || !_app) return;
    _app->frame();
    // the keyboard follows the text field of the UI: shown while one has the focus, hidden after
    const bool want = ImGui::GetIO().WantTextInput;
    AVView* v = (AVView*)self.view;
    if (want && !v.isFirstResponder) {
        v.autocorrectionType = UITextAutocorrectionTypeNo;
        v.autocapitalizationType = UITextAutocapitalizationTypeNone;
        v.spellCheckingType = UITextSpellCheckingTypeNo;
        v.keyboardType = UIKeyboardTypeNumbersAndPunctuation;   // (the fields of ArchViz are mostly lengths)
        [v becomeFirstResponder];
    } else if (!want && v.isFirstResponder) [v resignFirstResponder];
}

@end

@interface AVAppDelegate : UIResponder <UIApplicationDelegate>
@property(strong, nonatomic) UIWindow* window;
@end

@implementation AVAppDelegate
- (BOOL)application:(UIApplication*)app didFinishLaunchingWithOptions:(NSDictionary*)options {
    self.window = [[UIWindow alloc] initWithFrame:[UIScreen mainScreen].bounds];
    self.window.rootViewController = [[AVViewController alloc] init];
    [self.window makeKeyAndVisible];
    return YES;
}
@end

int main(int argc, char* argv[]) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([AVAppDelegate class]));
    }
}
