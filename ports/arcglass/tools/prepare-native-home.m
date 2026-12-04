// macOS-only build asset preparation. No TV, network, or application control.
#import <AppKit/AppKit.h>
#include <CommonCrypto/CommonDigest.h>
#include <math.h>

static NSString *output;
static NSMutableArray *textures, *quads;
static NSMutableDictionary *bindings;
static NSMutableArray *favoriteSprites, *appSprites, *clockGlyphs;
static void require(BOOL ok, NSString *message) {
  if (!ok) { fprintf(stderr,"native-home assets: %s\n",message.UTF8String); exit(1); }
}
static NSBitmapImageRep *bitmap(int w,int h) {
  require(w>0 && h>0 && w<=4096 && h<=4096,@"Invalid bitmap size");
  NSBitmapImageRep *b=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:0 bytesPerRow:w*4 bitsPerPixel:32];
  require(b!=nil,@"Bitmap allocation failed");
  [b setProperty:NSImageColorSyncProfileData withValue:NSColorSpace.sRGBColorSpace.ICCProfileData];
  memset(b.bitmapData,0,b.bytesPerRow*b.pixelsHigh);return b;
}
static void begin(NSBitmapImageRep *b) {
  [NSGraphicsContext saveGraphicsState];
  CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context=CGBitmapContextCreate(b.bitmapData,b.pixelsWide,b.pixelsHigh,8,b.bytesPerRow,space,kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(space);require(context!=NULL,@"Cannot create sRGB bitmap context");
  // All build assets use the same top-left coordinate system as the web page.
  CGContextTranslateCTM(context,0,b.pixelsHigh); CGContextScaleCTM(context,1,-1);
  // NSImage/text must also know that the destination uses flipped coordinates.
  NSGraphicsContext *g=[NSGraphicsContext graphicsContextWithCGContext:context flipped:YES];
  [NSGraphicsContext setCurrentContext:g];
  CGContextRelease(context);
  g.imageInterpolation=NSImageInterpolationHigh;
}
static void end(void) {
  NSGraphicsContext *current=NSGraphicsContext.currentContext;
  CGContextFlush(current.CGContext);[current flushGraphics];
  [NSGraphicsContext restoreGraphicsState];
}
static NSImage *image(NSString *path) {
  NSImage *im=[[NSImage alloc] initWithContentsOfFile:path];
  require(im!=nil,[NSString stringWithFormat:@"Cannot decode %@",path]); return im;
}
static void drawCover(NSImage *im,NSRect r) {
  NSSize s=im.size; require(s.width>0 && s.height>0,@"Invalid source dimensions");
  double scale=fmax(r.size.width/s.width,r.size.height/s.height);
  NSRect dest=NSMakeRect(NSMidX(r)-s.width*scale/2,NSMidY(r)-s.height*scale/2,s.width*scale,s.height*scale);
  [NSGraphicsContext saveGraphicsState]; NSRectClip(r);
  [im drawInRect:dest fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
  [NSGraphicsContext restoreGraphicsState];
}
static void youtubeFilter(NSString *path,int width,int height) {
  // CoreSVG omits this SVG's feColorMatrix. Apply its exact white RGB/retained
  // alpha operation to the approved embedded image inside the approved clip.
  NSXMLDocument *xml=[[NSXMLDocument alloc]initWithContentsOfURL:[NSURL fileURLWithPath:path] options:0 error:NULL];
  NSArray *nodes=[xml nodesForXPath:@"//*[local-name()='image' and @id='logo']" error:NULL];
  require(nodes.count==1,@"Missing approved YouTube embedded artwork");NSXMLElement *node=nodes[0];
  NSString *href=[[node attributeForName:@"xlink:href"] stringValue];NSRange comma=[href rangeOfString:@","];
  require(comma.location!=NSNotFound,@"Invalid embedded artwork");
  NSData *data=[[NSData alloc]initWithBase64EncodedString:[href substringFromIndex:comma.location+1] options:0];
  NSImage *im=[[NSImage alloc]initWithData:data];require(im!=nil,@"Invalid YouTube artwork");
  NSBitmapImageRep *mask=bitmap(width,height);begin(mask);
  double sx=width/512.0,sy=height/270.0;
  [im drawInRect:NSMakeRect(48*sx,88*sy,416*sx,94*sy) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];end();
  for(int y=0;y<height;y++)for(int x=0;x<width;x++){unsigned char *p=mask.bitmapData+y*mask.bytesPerRow+x*4;if(x<187*sx)memset(p,0,4);else p[0]=p[1]=p[2]=p[3];}
  NSImage *white=[[NSImage alloc]initWithSize:NSMakeSize(width,height)];[white addRepresentation:mask];
  [white drawInRect:NSMakeRect(0,0,width,height) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
}
static NSData *straight(NSBitmapImageRep *b) {
  NSMutableData *d=[NSMutableData dataWithLength:b.pixelsWide*b.pixelsHigh*4];
  unsigned char *dst=d.mutableBytes,*src=b.bitmapData;
  for(NSInteger y=0;y<b.pixelsHigh;y++) for(NSInteger x=0;x<b.pixelsWide;x++) {
    unsigned char *p=src+y*b.bytesPerRow+x*4,*q=dst+(y*b.pixelsWide+x)*4;
    q[3]=p[3]; for(int c=0;c<3;c++) q[c]=p[3]?(unsigned char)fmin(255,round(p[c]*255.0/p[3])):0;
  }
  return d;
}
static int save(NSString *name,NSBitmapImageRep *b) {
  NSUInteger total=0;for(NSDictionary *t in textures)total+=[t[@"bytes"] unsignedIntegerValue];
  require(textures.count<16 && (NSUInteger)b.pixelsWide*b.pixelsHigh*4<=32*1024*1024-total,@"Texture count or32MiB budget exceeded");
  NSData *d=straight(b); require([d writeToFile:[output stringByAppendingPathComponent:name] atomically:YES],@"Cannot write RGBA asset");
  unsigned char digest[CC_SHA256_DIGEST_LENGTH];CC_SHA256(d.bytes,(CC_LONG)d.length,digest);
  NSMutableString *hash=[NSMutableString string];for(unsigned i=0;i<sizeof(digest);i++)[hash appendFormat:@"%02x",digest[i]];
  int index=(int)textures.count; [textures addObject:@{ @"name":name,@"width":@(b.pixelsWide),@"height":@(b.pixelsHigh),@"bytes":@(d.length),@"sha256":hash }]; return index;
}
static void quad(double x,double y,double w,double h,double radius,double opacity,int texture) {
  [quads addObject:[NSString stringWithFormat:@"quad %.5f %.5f %.5f %.5f %.5f %.5f 1 1 1 1 %d 0 0 1 1",x,y,w,h,radius,opacity,texture]];
}
static void blur(NSBitmapImageRep *b,double sigma) {
  int w=(int)b.pixelsWide,h=(int)b.pixelsHigh,r=(int)ceil(3*sigma);
  float *temp=calloc((size_t)w*h*4,sizeof(float)),*kernel=calloc(2*r+1,sizeof(float)); require(temp&&kernel,@"Blur allocation failed");
  double sum=0; for(int i=-r;i<=r;i++){ kernel[i+r]=(float)exp(-(double)i*i/(2*sigma*sigma));sum+=kernel[i+r]; }
  for(int i=0;i<2*r+1;i++)kernel[i]/=sum;
  unsigned char *p=b.bitmapData;
  for(int y=0;y<h;y++)for(int x=0;x<w;x++)for(int c=0;c<4;c++) {
    double value=0;for(int i=-r;i<=r;i++){int sx=MAX(0,MIN(w-1,x+i));value+=p[y*b.bytesPerRow+sx*4+c]*kernel[i+r];}temp[((size_t)y*w+x)*4+c]=(float)value;
  }
  for(int y=0;y<h;y++)for(int x=0;x<w;x++)for(int c=0;c<4;c++) {
    double value=0;for(int i=-r;i<=r;i++){int sy=MAX(0,MIN(h-1,y+i));value+=temp[((size_t)sy*w+x)*4+c]*kernel[i+r];}p[y*b.bytesPerRow+x*4+c]=(unsigned char)round(value);
  }
  free(temp);free(kernel);
}
static void writePNG(NSString *raw,int w,int h,NSString *path) {
  NSData *data=[NSData dataWithContentsOfFile:raw];require(data.length==(NSUInteger)w*h*4,@"Incorrect RGBA preview length");
  NSBitmapImageRep *b=bitmap(w,h); unsigned char *d=b.bitmapData;const unsigned char *s=data.bytes;
  // The native harness writes straight top-row-first RGBA.
  for(int y=0;y<h;y++)for(int x=0;x<w;x++){unsigned char *p=d+y*b.bytesPerRow+x*4;const unsigned char *q=s+((size_t)y*w+x)*4;p[3]=q[3];for(int c=0;c<3;c++)p[c]=(unsigned char)((q[c]*q[3]+127)/255);}
  require([[b representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES],@"Cannot write preview PNG");
}
static void selfTest(void) {
  NSBitmapImageRep *source=bitmap(2,2);unsigned char pixels[]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
  memcpy(source.bitmapData,pixels,16);NSImage *im=[[NSImage alloc]initWithSize:NSMakeSize(2,2)];[im addRepresentation:source];
  NSBitmapImageRep *dest=bitmap(2,2);begin(dest);drawCover(im,NSMakeRect(0,0,2,2));end();
  require(!memcmp(straight(dest).bytes,pixels,16),@"Top-row-first image orientation self-test failed");
  NSBitmapImageRep *alpha=bitmap(1,1);unsigned char *p=alpha.bitmapData;p[0]=128;p[3]=128;
  const unsigned char *q=straight(alpha).bytes;require(q[0]==255&&q[1]==0&&q[2]==0&&q[3]==128,@"Straight alpha conversion self-test failed");
  puts("Asset orientation and alpha self-tests passed");
}
static NSImage *bitmapImage(NSBitmapImageRep *b) {
  NSImage *im=[[NSImage alloc]initWithSize:NSMakeSize(b.pixelsWide,b.pixelsHigh)];[im addRepresentation:b];return im;
}
static NSColor *hexColor(unsigned rgb,double alpha) {
  return [NSColor colorWithSRGBRed:((rgb>>16)&255)/255.0 green:((rgb>>8)&255)/255.0 blue:(rgb&255)/255.0 alpha:alpha];
}
static void paletteSelfTest(void) {
  NSBitmapImageRep *b=bitmap(1,1);begin(b);[hexColor(0x282c33,1)setFill];NSRectFill(NSMakeRect(0,0,1,1));end();
  const unsigned char *p=b.bitmapData;require(p[0]==0x28&&p[1]==0x2c&&p[2]==0x33&&p[3]==255,@"CSS sRGB palette self-test failed");
  puts("CSS sRGB palette self-test passed");
}
static void saturate(NSBitmapImageRep *b,double amount) {
  for(NSInteger y=0;y<b.pixelsHigh;y++)for(NSInteger x=0;x<b.pixelsWide;x++) {
    unsigned char *p=b.bitmapData+y*b.bytesPerRow+x*4;double l=.2126*p[0]+.7152*p[1]+.0722*p[2];
    for(int c=0;c<3;c++)p[c]=(unsigned char)fmax(0,fmin(255,l+amount*(p[c]-l)));
  }
}
static void requireMaterial(NSBitmapImageRep *b,NSString *name) {
  unsigned low[3]={255,255,255},high[3]={0,0,0};
  for(NSInteger y=0;y<b.pixelsHigh;y++)for(NSInteger x=0;x<b.pixelsWide;x++) {
    const unsigned char *p=b.bitmapData+y*b.bytesPerRow+x*4;
    require(p[3]==255,[name stringByAppendingString:@" must remain opaque"]);
    for(int c=0;c<3;c++){low[c]=MIN(low[c],p[c]);high[c]=MAX(high[c],p[c]);}
  }
  require(high[0]>low[0]||high[1]>low[1]||high[2]>low[2],[name stringByAppendingString:@" lost spatial image data"]);
}
static NSBitmapImageRep *gridFrost(NSImage *source) {
  NSBitmapImageRep *overscan=bitmap(384,216);begin(overscan);drawCover(source,NSMakeRect(0,0,384,216));end();requireMaterial(overscan,@"Frost overscan");blur(overscan,8);saturate(overscan,1.1);
  NSBitmapImageRep *grid=bitmap(320,180);
  for(int y=0;y<180;y++)memcpy(grid.bitmapData+y*grid.bytesPerRow,overscan.bitmapData+(y+18)*overscan.bytesPerRow+32*4,320*4);
  requireMaterial(grid,@"Frost crop");
  // Creating another bitmap CGContext can clear its destination. Keep this
  // opaque CPU crop intact and composite the approved .18 tint directly.
  const unsigned char tint[3]={4,6,12};
  for(int y=0;y<180;y++)for(int x=0;x<320;x++){unsigned char *p=grid.bitmapData+y*grid.bytesPerRow+x*4;for(int c=0;c<3;c++)p[c]=(unsigned char)round(p[c]*.82+tint[c]*.18);p[3]=255;}
  requireMaterial(grid,@"Grid frost");return grid;
}
static void materialSelfTest(void) {
  NSBitmapImageRep *pattern=bitmap(384,216);
  for(int y=0;y<216;y++)for(int x=0;x<384;x++){unsigned char *p=pattern.bitmapData+y*pattern.bytesPerRow+x*4;p[x<192?0:2]=255;p[3]=255;}
  NSBitmapImageRep *grid=gridFrost(bitmapImage(pattern));
  const unsigned char *left=grid.bitmapData,*right=grid.bitmapData+319*4;
  require(left[0]>200&&left[2]<10&&right[2]>200&&right[0]<10,@"Frost blur/crop/tint self-test lost source pixels");
  NSBitmapImageRep *deck=bitmap(960,540);begin(deck);drawCover(bitmapImage(grid),NSMakeRect(0,0,960,540));end();blur(deck,10.5);saturate(deck,1.25);requireMaterial(deck,@"Frost shelf self-test");
  puts("Opaque spatial frost and shelf-cache self-tests passed");
}
static int role(NSString *name,NSString *file,NSBitmapImageRep *b) {
  int index=save(file,b);bindings[name]=@(index);return index;
}
static NSDictionary *sprite(int texture,int x,int y,int w,int h,int aw,int ah) {
  require(x>=0&&y>=0&&w>0&&h>0&&x+w<=aw&&y+h<=ah,@"Atlas cell outside texture");
  return @{@"texture":@(texture),@"uv":@[@(x/(double)aw),@(y/(double)ah),@(w/(double)aw),@(h/(double)ah)]};
}
static void putExtruded(NSBitmapImageRep *atlas,NSBitmapImageRep *cell,int x,int y) {
  const int gutter=2,w=(int)cell.pixelsWide,h=(int)cell.pixelsHigh;
  require(x>=gutter&&y>=gutter&&x+w+gutter<=atlas.pixelsWide&&y+h+gutter<=atlas.pixelsHigh,@"Atlas gutter outside texture");
  for(int dy=-gutter;dy<h+gutter;dy++)for(int dx=-gutter;dx<w+gutter;dx++) {
    const unsigned char *src=cell.bitmapData+MAX(0,MIN(h-1,dy))*cell.bytesPerRow+MAX(0,MIN(w-1,dx))*4;
    memcpy(atlas.bitmapData+(y+dy)*atlas.bytesPerRow+(x+dx)*4,src,4);
  }
}
static void atlasSelfTest(void) {
  NSBitmapImageRep *a=bitmap(8,8),*cell=bitmap(2,2);unsigned char c[]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
  memcpy(cell.bitmapData,c,sizeof(c));putExtruded(a,cell,2,2);
  require(!memcmp(a.bitmapData,c,4)&&!memcmp(a.bitmapData+5*a.bytesPerRow+5*4,c+12,4),@"Atlas extrusion self-test failed");
  NSDictionary *s=sprite(0,2,2,2,2,8,8);require([s[@"uv"][0] doubleValue]==.25&&[s[@"uv"][2] doubleValue]==.25,@"Atlas UV self-test failed");
  puts("Atlas gutter and UV self-tests passed");
}
static void spriteQuad(double x,double y,double w,double h,double radius,double brightness,NSDictionary *s) {
  NSArray *uv=s[@"uv"];
  [quads addObject:[NSString stringWithFormat:@"quad %.7f %.7f %.7f %.7f %.7f 1 %.7f %.7f %.7f 1 %@ %.9f %.9f %.9f %.9f",x,y,w,h,radius,brightness,brightness,brightness,s[@"texture"],[uv[0] doubleValue],[uv[1] doubleValue],[uv[2] doubleValue],[uv[3] doubleValue]]];
}
static void tileLabel(NSString *name,double w,double h) {
  NSDictionary *attrs=@{NSFontAttributeName:[NSFont systemFontOfSize:MIN(w/8,30) weight:NSFontWeightSemibold],
                        NSForegroundColorAttributeName:NSColor.whiteColor};
  NSSize size=[name sizeWithAttributes:attrs];
  [name drawAtPoint:NSMakePoint((w-size.width)/2,(h-size.height)/2) withAttributes:attrs];
}
static NSBitmapImageRep *favorite(NSString *launcher,int i,int w,int h) {
  NSArray *files=@[@"stremio-wordmark.png",@"nuvio-wordmark.png",@"youtube-dark.svg",@"appletv-pearl.svg",@"netflix.png",@"spotify.png"];
  double trims[]={8.2,3.8,0,0,0,0};NSString *path=[[launcher stringByAppendingPathComponent:@"icons/banners"]stringByAppendingPathComponent:files[i]];
  NSBitmapImageRep *b=bitmap(w,h);begin(b);
  [hexColor(i==0?0x0a0a0c:0x0b0b0e,1) setFill];NSRectFill(NSMakeRect(0,0,w,h));
  if (![[NSFileManager defaultManager] fileExistsAtPath:path]) {
    tileLabel(@[@"Stremio",@"Nuvio",@"YouTube",@"Apple TV",@"Netflix",@"Spotify"][i],w,h);
    end();return b;
  }
  NSImage *im=image(path);
  if(trims[i]) {
    [im drawInRect:NSMakeRect(0,-h*.15,w,h*1.3) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
    [NSGraphicsContext saveGraphicsState];NSRectClip(NSMakeRect(0,h*trims[i]/100,w,h*(1-2*trims[i]/100)));drawCover(im,NSMakeRect(0,0,w,h));[NSGraphicsContext restoreGraphicsState];
  } else drawCover(im,NSMakeRect(0,0,w,h));
  if(i==2)youtubeFilter(path,w,h);end();return b;
}
static NSBitmapImageRep *application(NSString *launcher,int i,int w,int h) {
  NSArray *files=@[@"browser.png",@"",@"channels.png",@"ondemand.png",@"art.png",@"store.png",@"weather.png",@"kids.png",@"smartlife.png",@"manual.png",@"vhome.png"];
  unsigned colors[]={0x282c33,0x4658e5,0x0f1219,0xe9752c,0x1ba0cb,0x0f1219,0xf36f21,0x3e6eff,0x4c6dee,0x0f1219,0x000000};
  NSBitmapImageRep *b=bitmap(w,h);begin(b);[hexColor(colors[i],1) setFill];NSRectFill(NSMakeRect(0,0,w,h));
  if(i==1) {
    NSGradient *g=[[NSGradient alloc]initWithStartingColor:hexColor(0x4658e5,1) endingColor:hexColor(0x3034b7,1)];
    double dx=sin(155*M_PI/180),dy=-cos(155*M_PI/180),length=w*fabs(dx)+h*fabs(dy);
    [g drawFromPoint:NSMakePoint(w/2.0-dx*length/2,h/2.0-dy*length/2) toPoint:NSMakePoint(w/2.0+dx*length/2,h/2.0+dy*length/2) options:NSGradientDrawsBeforeStartingLocation|NSGradientDrawsAfterEndingLocation];
    NSDictionary *attrs=@{NSFontAttributeName:[NSFont fontWithName:@"HelveticaNeue-Medium" size:28.5]?:[NSFont systemFontOfSize:28.5 weight:NSFontWeightMedium],NSForegroundColorAttributeName:hexColor(0xd9e3ff,1),NSKernAttributeName:@2.4};
    NSSize text=[@"Sources"sizeWithAttributes:attrs];double iw=36,gap=12,left=(w-iw-gap-text.width)/2;
    NSString *svg=@"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\" fill=\"#d9e3ff\"><rect x=\"2\" y=\"2\" width=\"20\" height=\"20\" rx=\"2\" opacity=\".25\"/><path d=\"M12 5 5 14h14zM5 16h14v3H5z\"/></svg>";
    NSImage *im=[[NSImage alloc]initWithData:[svg dataUsingEncoding:NSUTF8StringEncoding]];require(im!=nil,@"Sources SVG unavailable");
    [im drawInRect:NSMakeRect(left,(h-iw)/2,iw,iw)fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
    [@"Sources"drawAtPoint:NSMakePoint(left+iw+gap,(h-text.height)/2)withAttributes:attrs];
  } else {
    // AppKit sniffs actual image data, including JPEG store artwork named .png.
    NSString *icon=[[launcher stringByAppendingPathComponent:@"icons/store"]stringByAppendingPathComponent:files[i]];
    if (![[NSFileManager defaultManager] fileExistsAtPath:icon]) {
      tileLabel(@[@"TV Browser",@"Sources",@"TV Channels",@"On Demand",@"Art",@"Store",@"Weather",@"Kids",@"Smart Life",@"Manual",@"Home"][i],w,h);
      end();return b;
    }
    NSImage *im=image(icon);
    NSSize size=im.size;double extent=111,scale=fmin(extent/size.width,extent/size.height);
    NSRect dest=NSMakeRect((w-size.width*scale)/2,(h-size.height*scale)/2,size.width*scale,size.height*scale);
    [im drawInRect:dest fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
  }
  end();return b;
}
static NSString *uvText(NSArray *uv) {
  return [NSString stringWithFormat:@"%.9f %.9f %.9f %.9f",[uv[0] doubleValue],[uv[1] doubleValue],[uv[2] doubleValue],[uv[3] doubleValue]];
}
int main(int argc,const char **argv) { @autoreleasepool {
  if(argc==2&&!strcmp(argv[1],"--self-test")){selfTest();atlasSelfTest();paletteSelfTest();materialSelfTest();return 0;}
  if(argc==6&&!strcmp(argv[1],"--png")){writePNG(@(argv[2]),atoi(argv[3]),atoi(argv[4]),@(argv[5]));return 0;}
  require(argc==3||(argc==5&&!strcmp(argv[3],"--wallpaper")),@"Usage: prepare-native-home <repository-root> <build-output> [--wallpaper <basename>]; or --png <rgba> <w> <h> <png>");
  NSString *root=@(argv[1]),*wallpaper=argc==5?@(argv[4]):@"bg1.png";output=@(argv[2]);
  NSCharacterSet *bad=[[NSCharacterSet characterSetWithCharactersInString:@"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-"]invertedSet];
  require(wallpaper.length>0&&wallpaper.length<=127&&[wallpaper rangeOfString:@".."].location==NSNotFound&&[wallpaper rangeOfCharacterFromSet:bad].location==NSNotFound,@"Wallpaper must be an ASCII basename");
  textures=[NSMutableArray array];quads=[NSMutableArray array];bindings=[NSMutableDictionary dictionary];favoriteSprites=[NSMutableArray array];appSprites=[NSMutableArray array];clockGlyphs=[NSMutableArray array];
  require([[NSFileManager defaultManager]createDirectoryAtPath:output withIntermediateDirectories:YES attributes:nil error:nil],@"Cannot create output directory");
  NSString *launcher=[root stringByAppendingPathComponent:@"launcher"],*wallPath=[[launcher stringByAppendingPathComponent:@"wallpapers"]stringByAppendingPathComponent:wallpaper];
  if (![[NSFileManager defaultManager] fileExistsAtPath:wallPath]) {
    wallPath=[[root stringByAppendingPathComponent:@"../../launcher/bg"]stringByAppendingPathComponent:wallpaper];
  }
  NSDictionary *st=[[NSFileManager defaultManager]attributesOfItemAtPath:wallPath error:nil];require([st[NSFileType]isEqual:NSFileTypeRegular]&&[st[NSFileSize]unsignedLongLongValue]<=32*1024*1024,@"Wallpaper must be a bounded regular image");
  NSImage *source=image(wallPath);NSBitmapImageRep *bg=bitmap(1920,1080);begin(bg);drawCover(source,NSMakeRect(0,0,1920,1080));
  NSGradient *veil=[[NSGradient alloc]initWithColorsAndLocations:hexColor(0x04060c,.42),0.0,hexColor(0x04060c,.10),.45,hexColor(0x04060c,.70),1.0,nil];
  [veil drawFromPoint:NSMakePoint(0,0)toPoint:NSMakePoint(0,1080)options:0];end();
  int background=role(@"wallpaper",@"wallpaper.rgba",bg);
  NSBitmapImageRep *small=bitmap(960,540);begin(small);drawCover(bitmapImage(bg),NSMakeRect(0,0,960,540));end();blur(small,10.5);saturate(small,1.25);requireMaterial(small,@"Shelf blur");
  int deckBlur=role(@"deck_blur",@"deck-blur.rgba",small);
  // Exact successful web frost preparation: raw image zoom1.2, blur8 at320x180,
  // saturation1.1, then the .18 dark tint. CSS .65 is only a failure fallback.
  NSBitmapImageRep *grid=gridFrost(source);
  role(@"grid_frost",@"grid-frost.rgba",grid);
  NSBitmapImageRep *gridDeck=bitmap(960,540);begin(gridDeck);drawCover(bitmapImage(grid),NSMakeRect(0,0,960,540));end();blur(gridDeck,10.5);saturate(gridDeck,1.25);requireMaterial(gridDeck,@"Grid shelf blur");
  role(@"grid_deck_blur",@"grid-deck-blur.rgba",gridDeck);
  NSBitmapImageRep *shadow=bitmap(1920,360);begin(shadow);[hexColor(0,.45)setFill];[[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(48,81,1824,190.5)xRadius:40.5 yRadius:40.5]fill];end();blur(shadow,30);
  int shelfShadow=role(@"shelf_shadow",@"shelf-shadow.rgba",shadow);
  NSBitmapImageRep *tint=bitmap(1824,191);begin(tint);
  NSGradient *glass=[[NSGradient alloc]initWithColorsAndLocations:hexColor(0xffffff,.13),0.0,hexColor(0xffffff,.06),.45,hexColor(0xffffff,.05),1.0,nil];
  [glass drawFromPoint:NSMakePoint(0,0)toPoint:NSMakePoint(0,191)options:0];[hexColor(0xffffff,.25)setFill];NSRectFill(NSMakeRect(0,0,1824,2.25));[hexColor(0xffffff,.06)setFill];NSRectFill(NSMakeRect(0,189.5,1824,1.5));end();
  int glassTint=role(@"glass_tint",@"glass-tint.rgba",tint);
  NSBitmapImageRep *focusShadow=bitmap(512,384);begin(focusShadow);[hexColor(0,.55)setFill];double fw=171*1.07*1.5,fh=90*1.07*1.5;
  [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect((512-fw)/2,(384-fh)/2,fw,fh)xRadius:16*1.07*1.5 yRadius:16*1.07*1.5]fill];end();blur(focusShadow,22.5);
  int focusShadowIndex=role(@"focus_shadow",@"focus-shadow.rgba",focusShadow);
  NSBitmapImageRep *favAtlas=bitmap(2048,256);
  for(int i=0;i<6;i++)putExtruded(favAtlas,favorite(launcher,i,257,135),2+i*261,2);
  int favorites=save(@"favorites-atlas.rgba",favAtlas);
  for(int i=0;i<6;i++)[favoriteSprites addObject:sprite(favorites,2+i*261,2,257,135,2048,256)];
  NSBitmapImageRep *appsAtlas=bitmap(2048,512);
  for(int i=0;i<11;i++)putExtruded(appsAtlas,application(launcher,i,257,135),2+(i%6)*261,2+(i/6)*139);
  int apps=save(@"apps-atlas.rgba",appsAtlas);
  for(int i=0;i<11;i++)[appSprites addObject:sprite(apps,2+(i%6)*261,2+(i/6)*139,257,135,2048,512)];
  NSBitmapImageRep *bar=bitmap(1920,105);begin(bar);
  NSString *html=[NSString stringWithContentsOfFile:[launcher stringByAppendingPathComponent:@"index.html"]encoding:NSUTF8StringEncoding error:nil];
  NSArray *ids=@[@"gear",@"wallpaper-button",@"wifib"];
  for(int i=0;i<3;i++) {
    NSRange start=[html rangeOfString:[NSString stringWithFormat:@"id=\"%@\"",ids[i]]];require(start.location!=NSNotFound,@"Missing approved topbar icon");
    NSString *tail=[html substringFromIndex:start.location];NSRange a=[tail rangeOfString:@"<svg"],z=[tail rangeOfString:@"</svg>"];require(a.location!=NSNotFound&&z.location>a.location,@"Missing SVG");
    NSString *svg=[tail substringWithRange:NSMakeRange(a.location,z.location+6-a.location)];svg=[svg stringByReplacingOccurrencesOfString:@"<svg "withString:@"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"20\" fill=\"none\" stroke=\"white\" stroke-width=\"1.8\" "];
    NSImage *im=[[NSImage alloc]initWithData:[svg dataUsingEncoding:NSUTF8StringEncoding]];require(im!=nil,@"Host SVG decoder unavailable");
    [im drawInRect:NSMakeRect((43+i*44+12)*1.5,35*1.5,30,30)fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
  }
  end();int topbar=role(@"topbar",@"topbar.rgba",bar);
  NSBitmapImageRep *topFocus=bitmap(92,72);begin(topFocus);
  NSBezierPath *glow=[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(1,1,90,70)xRadius:35 yRadius:35];glow.lineWidth=2;[hexColor(0x78aaff,.25)setStroke];[glow stroke];
  NSBezierPath *button=[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(2,2,88,68)xRadius:34 yRadius:34];[hexColor(0xffffff,.14)setFill];[button fill];
  NSBezierPath *border=[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(3,3,86,66)xRadius:33 yRadius:33];border.lineWidth=2;[hexColor(0xffffff,.35)setStroke];[border stroke];end();
  role(@"top_focus",@"top-focus.rgba",topFocus);
  NSBitmapImageRep *title=bitmap(450,54);begin(title);
  NSDictionary *titleAttrs=@{NSFontAttributeName:[NSFont fontWithName:@"HelveticaNeue-Medium"size:36]?:[NSFont systemFontOfSize:36 weight:NSFontWeightSemibold],NSForegroundColorAttributeName:hexColor(0xeef2f8,.85),NSKernAttributeName:@1.5};
  [@"All apps"drawAtPoint:NSMakePoint(0,0)withAttributes:titleAttrs];end();int titleIndex=role(@"title",@"grid-title.rgba",title);
  NSBitmapImageRep *clockAtlas=bitmap(512,64);NSString *alphabet=@"0123456789:";
  NSDictionary *clockAttrs=@{NSFontAttributeName:[NSFont fontWithName:@"HelveticaNeue-Bold"size:31.5]?:[NSFont boldSystemFontOfSize:31.5],NSForegroundColorAttributeName:NSColor.whiteColor};
  for(int i=0;i<11;i++) {NSString *ch=[alphabet substringWithRange:NSMakeRange(i,1)];NSBitmapImageRep *cell=bitmap(40,60);begin(cell);[ch drawAtPoint:NSMakePoint(0,0)withAttributes:clockAttrs];end();putExtruded(clockAtlas,cell,2+i*44,2);}
  int glyphTexture=save(@"clock-atlas.rgba",clockAtlas);
  for(int i=0;i<11;i++) {NSString *ch=[alphabet substringWithRange:NSMakeRange(i,1)];NSMutableDictionary *g=[sprite(glyphTexture,2+i*44,2,40,60,512,64)mutableCopy];g[@"width"]=@(40/1.5);g[@"height"]=@(60/1.5);g[@"advance"]=@([ch sizeWithAttributes:clockAttrs].width/1.5+1);[clockGlyphs addObject:g];}
  // Retain a compatible static scene for a simple collapsed screenshot. Runtime
  // navigation/clock instead uses catalog.txt and the portable scene assembler.
  quad(0,0,1280,720,0,1,background);quad(0,480,1280,240,0,1,shelfShadow);
  spriteQuad(32,520,1216,127,27,1,@{@"texture":@(deckBlur),@"uv":@[@(32/1280.0),@(520/720.0),@(1216/1280.0),@(127/720.0)]});
  quad(32,520,1216,127,27,1,glassTint);quad(132.5-512/3.0,583.5+10-384/3.0,512/1.5,384/1.5,0,1,focusShadowIndex);
  for(int i=0;i<6;i++){double s=i==0?1.07:1; spriteQuad(47+i*203+(171-171*s)/2,538.5+(90-90*s)/2,171*s,90*s,16*s,i==0?1:.9,favoriteSprites[i]);}
  quad(0,0,1280,70,0,1,topbar);quad(56,688,300,36,0,1,titleIndex);
  NSDateFormatter *format=[[NSDateFormatter alloc]init];format.dateFormat=@"HH:mm";NSString *clock=[format stringFromDate:NSDate.date];double clockWidth=0;
  for(int i=0;i<5;i++){unichar ch=[clock characterAtIndex:i];clockWidth+=[clockGlyphs[ch==':'?10:ch-'0'][@"advance"]doubleValue];}
  double clockX=1216-clockWidth;
  for(int i=0;i<5;i++){unichar ch=[clock characterAtIndex:i];NSDictionary *g=clockGlyphs[ch==':'?10:ch-'0'];spriteQuad(clockX,43/1.5,[g[@"width"]doubleValue],[g[@"height"]doubleValue],0,1,g);clockX+=[g[@"advance"]doubleValue];}
  NSMutableString *scene=[NSMutableString stringWithString:@"# Native collapsed Home compatibility snapshot; runtime uses catalog.txt.\n"];
  for(NSDictionary *t in textures)[scene appendFormat:@"texture %@ %@ %@\n",t[@"name"],t[@"width"],t[@"height"]];for(NSString *q in quads)[scene appendFormat:@"%@\n",q];
  require([scene writeToFile:[output stringByAppendingPathComponent:@"scene.txt"]atomically:YES encoding:NSUTF8StringEncoding error:nil],@"Cannot write scene");
  NSMutableString *hashInput=[NSMutableString string];for(NSDictionary *t in textures)[hashInput appendFormat:@"%@:%@:%@:%@\n",t[@"name"],t[@"width"],t[@"height"],t[@"sha256"]];
  NSDictionary *catalogMetadata=@{@"bindings":bindings,@"favorites":favoriteSprites,@"apps":appSprites,@"glyphs":clockGlyphs};
  [hashInput appendString:[[NSString alloc]initWithData:[NSJSONSerialization dataWithJSONObject:catalogMetadata options:NSJSONWritingSortedKeys error:nil]encoding:NSUTF8StringEncoding]];
  NSData *hashData=[hashInput dataUsingEncoding:NSUTF8StringEncoding];unsigned char digest[32];CC_SHA256(hashData.bytes,(CC_LONG)hashData.length,digest);uint64_t revision=0;for(int i=0;i<8;i++)revision=(revision<<8)|digest[i];if(!revision)revision=1;
  NSMutableString *catalog=[NSMutableString stringWithFormat:@"# Native Home prepared resource catalog. UVs exclude extruded gutters.\nrevision %llu\n",(unsigned long long)revision];
  for(NSDictionary *t in textures)[catalog appendFormat:@"texture %@ %@ %@\n",t[@"name"],t[@"width"],t[@"height"]];
  for(NSString *name in [[bindings allKeys]sortedArrayUsingSelector:@selector(compare:)])[catalog appendFormat:@"bind %@ %@\n",name,bindings[name]];
  for(int kind=0;kind<2;kind++){NSArray *list=kind?appSprites:favoriteSprites;NSString *name=kind?@"app":@"favorite";for(NSUInteger i=0;i<list.count;i++)[catalog appendFormat:@"sprite %@ %lu %@ %@\n",name,(unsigned long)i,list[i][@"texture"],uvText(list[i][@"uv"])];}
  for(NSUInteger i=0;i<clockGlyphs.count;i++){NSDictionary *g=clockGlyphs[i];[catalog appendFormat:@"glyph %lu %@ %@ %.9f %.9f %.9f\n",(unsigned long)i,g[@"texture"],uvText(g[@"uv"]),[g[@"width"]doubleValue],[g[@"height"]doubleValue],[g[@"advance"]doubleValue]];}
  require([catalog writeToFile:[output stringByAppendingPathComponent:@"catalog.txt"]atomically:YES encoding:NSUTF8StringEncoding error:nil],@"Cannot write resource catalog");
  NSUInteger total=0;for(NSDictionary *t in textures)total+=[t[@"bytes"]unsignedIntegerValue];
  NSDictionary *manifest=@{@"logicalSize":@[@1280,@720],@"outputSize":@[@1920,@1080],@"textures":textures,@"textureBytes":@(total),@"revision":[NSString stringWithFormat:@"%llu",(unsigned long long)revision],@"wallpaper":wallpaper,@"bindings":bindings,@"favorites":favoriteSprites,@"apps":appSprites,@"glyphs":clockGlyphs,@"quads":@(quads.count),@"clockSnapshot":clock,@"font":@"host Helvetica Neue; TV font parity unverified",@"atlasGutterPixels":@2,@"scope":@"prepared native resources; portable scene/runtime owns navigation and clock; no TV control or installation"};
  NSData *json=[NSJSONSerialization dataWithJSONObject:manifest options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];require([json writeToFile:[output stringByAppendingPathComponent:@"assets.json"]atomically:YES],@"Cannot write manifest");
  printf("Prepared %lu textures, %lu compatibility quads, %lu RGBA bytes; revision %llu in %s\n",(unsigned long)textures.count,(unsigned long)quads.count,(unsigned long)total,(unsigned long long)revision,output.UTF8String);return 0;
}}
