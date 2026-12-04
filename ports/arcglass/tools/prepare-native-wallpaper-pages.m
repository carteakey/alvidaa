// Host-only AppKit software bitmaps. No GPU, TV, network or vendor APIs.
#import <AppKit/AppKit.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void require(BOOL condition, NSString *message) {
  if (!condition) { fprintf(stderr,"wallpaper pages: %s\n",message.UTF8String); exit(1); }
}
static NSColor *color(unsigned rgb) {
  return [NSColor colorWithSRGBRed:((rgb>>16)&255)/255.0 green:((rgb>>8)&255)/255.0
                            blue:(rgb&255)/255.0 alpha:1];
}
static NSBitmapImageRep *bitmap(void) {
  NSBitmapImageRep *b=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
      pixelsWide:1280 pixelsHigh:720 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES
      isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:0
      bytesPerRow:1280*4 bitsPerPixel:32];
  require(b!=nil,@"Cannot allocate page bitmap");
  [b setProperty:NSImageColorSyncProfileData withValue:NSColorSpace.sRGBColorSpace.ICCProfileData];
  memset(b.bitmapData,0,b.bytesPerRow*b.pixelsHigh);
  return b;
}
static void begin(NSBitmapImageRep *b) {
  [NSGraphicsContext saveGraphicsState];
  CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context=CGBitmapContextCreate(b.bitmapData,b.pixelsWide,b.pixelsHigh,
      8,b.bytesPerRow,space,kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(space);
  require(context!=NULL,@"Cannot create software sRGB page context");
  CGContextTranslateCTM(context,0,b.pixelsHigh);CGContextScaleCTM(context,1,-1);
  NSGraphicsContext *graphics=[NSGraphicsContext graphicsContextWithCGContext:context flipped:YES];
  [NSGraphicsContext setCurrentContext:graphics];
  CGContextRelease(context);
  graphics.imageInterpolation=NSImageInterpolationHigh;
}
static void end(void) {
  NSGraphicsContext *graphics=NSGraphicsContext.currentContext;
  CGContextFlush(graphics.CGContext);[graphics flushGraphics];
  [NSGraphicsContext restoreGraphicsState];
}
static void text(NSString *value,NSRect rect,double size,unsigned rgb,BOOL medium,
                 NSTextAlignment alignment) {
  NSMutableParagraphStyle *paragraph=[[NSMutableParagraphStyle alloc]init];
  paragraph.lineBreakMode=NSLineBreakByTruncatingTail;paragraph.alignment=alignment;
  NSFont *font=[NSFont fontWithName:medium?@"HelveticaNeue-Medium":@"HelveticaNeue" size:size];
  if (!font) font=[NSFont systemFontOfSize:size weight:medium?NSFontWeightMedium:NSFontWeightRegular];
  NSDictionary *attributes=@{NSFontAttributeName:font,NSForegroundColorAttributeName:color(rgb),
                              NSParagraphStyleAttributeName:paragraph};
  [value drawInRect:rect withAttributes:attributes];
}
static BOOL label(NSString *value) {
  if (![value isKindOfClass:NSString.class] || value.length<1 || value.length>128) return NO;
  return [value rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location==NSNotFound;
}
static NSImage *localImage(NSString *path) {
  require([path isKindOfClass:NSString.class]&&path.isAbsolutePath,@"Page image must be an absolute local path");
  NSDictionary *attributes=[[NSFileManager defaultManager] attributesOfItemAtPath:path error:NULL];
  require([attributes[NSFileType]isEqual:NSFileTypeRegular]&&
      [attributes[NSFileSize]unsignedLongLongValue]<=32*1024*1024,@"Page image must be a bounded regular local file");
  NSImage *image=[[NSImage alloc]initWithContentsOfFile:path];
  require(image!=nil&&image.size.width>0&&image.size.height>0,@"Cannot decode local page image");
  return image;
}
static void cover(NSImage *image,NSRect rect) {
  NSSize size=image.size;
  double scale=fmax(rect.size.width/size.width,rect.size.height/size.height);
  NSRect destination=NSMakeRect(NSMidX(rect)-size.width*scale/2,
      NSMidY(rect)-size.height*scale/2,size.width*scale,size.height*scale);
  [NSGraphicsContext saveGraphicsState];NSRectClip(rect);
  [image drawInRect:destination fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
      fraction:1 respectFlipped:YES hints:nil];
  [NSGraphicsContext restoreGraphicsState];
}
static NSData *opaqueRGB(NSBitmapImageRep *bitmap) {
  // Check all alpha first, including antialiased text/card edges over the opaque
  // page background. Write top-row-first RGB, never premultiplied RGBA.
  for (NSInteger y=0;y<720;y++) for (NSInteger x=0;x<1280;x++)
    require(bitmap.bitmapData[y*bitmap.bytesPerRow+x*4+3]==255,@"Page contains nonopaque pixels");
  NSMutableData *data=[NSMutableData dataWithLength:1280*720*3];
  unsigned char *destination=data.mutableBytes;
  for (NSInteger y=0;y<720;y++) for (NSInteger x=0;x<1280;x++)
    memcpy(destination+(y*1280+x)*3,bitmap.bitmapData+y*bitmap.bytesPerRow+x*4,3);
  return data;
}
int main(int argc,const char **argv) { @autoreleasepool {
  require(argc==3,@"Usage: prepare-native-wallpaper-pages <metadata.json> <existing-output-directory>");
  NSString *metadataPath=@(argv[1]),*output=@(argv[2]);
  NSDictionary *attributes=[[NSFileManager defaultManager]attributesOfItemAtPath:metadataPath error:NULL];
  require([attributes[NSFileType]isEqual:NSFileTypeRegular]&&
      [attributes[NSFileSize]unsignedLongLongValue]<=262144,@"Metadata must be a bounded regular local JSON file");
  NSData *data=[NSData dataWithContentsOfFile:metadataPath];
  NSDictionary *metadata=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
  require([metadata isKindOfClass:NSDictionary.class]&&
      [metadata[@"schema"]isEqual:@"arcglass-wallpaper-pages-1"],@"Invalid page metadata schema");
  NSArray *items=metadata[@"items"];
  require([items isKindOfClass:NSArray.class]&&items.count>0&&items.count<=64,@"Expected 1..64 wallpaper page items");
  BOOL isDirectory=NO;
  require([[NSFileManager defaultManager]fileExistsAtPath:output isDirectory:&isDirectory]&&isDirectory,
      @"Output must be an existing pack directory");
  NSUInteger pageCount=(items.count+8)/9;
  require(pageCount<=8,@"Wallpaper page count exceeds eight");
  NSMutableArray *images=[NSMutableArray arrayWithCapacity:items.count];
  NSMutableSet *ids=[NSMutableSet set];
  NSCharacterSet *badID=[[NSCharacterSet characterSetWithCharactersInString:@"abcdefghijklmnopqrstuvwxyz0123456789-"]invertedSet];
  for (NSDictionary *item in items) {
    require([item isKindOfClass:NSDictionary.class],@"Invalid wallpaper page item");
    NSString *identity=item[@"id"];
    require([identity isKindOfClass:NSString.class]&&identity.length>0&&identity.length<=63&&
        [identity rangeOfCharacterFromSet:badID].location==NSNotFound&&![identity hasPrefix:@"-"]&&
        ![ids containsObject:identity],@"Invalid or duplicate wallpaper page ID");
    require(label(item[@"name"])&&label(item[@"category"]),@"Invalid wallpaper page label");
    [ids addObject:identity];[images addObject:localImage(item[@"image"])];
  }
  // Refuse an existing page before drawing any page. The orchestrator supplies
  // a fresh directory; direct helper invocations also cannot replace a page.
  for (NSUInteger page=0;page<pageCount;page++) {
    NSString *path=[output stringByAppendingPathComponent:[NSString stringWithFormat:@"page-%lu.rgb",(unsigned long)page]];
    require(![[NSFileManager defaultManager]fileExistsAtPath:path],@"Output page already exists");
  }
  for (NSUInteger page=0;page<pageCount;page++) { @autoreleasepool {
    NSBitmapImageRep *b=bitmap();begin(b);
    [color(0x101724)setFill];NSRectFill(NSMakeRect(0,0,1280,720));
    text(@"Wallpapers",NSMakeRect(64,27,900,48),32,0xf0f4fb,YES,NSTextAlignmentLeft);
    text([NSString stringWithFormat:@"Page %lu / %lu",(unsigned long)page+1,(unsigned long)pageCount],
        NSMakeRect(1000,40,216,28),16,0xb4c2d8,NO,NSTextAlignmentRight);
    for (NSUInteger slot=0;slot<9;slot++) {
      NSUInteger index=page*9+slot;if(index>=items.count)break;
      NSDictionary *item=items[index];
      double x=64+400*(slot%3),y=96+200*(slot/3);
      NSRect card=NSMakeRect(x,y,352,180);
      [NSGraphicsContext saveGraphicsState];
      [[NSBezierPath bezierPathWithRoundedRect:card xRadius:12 yRadius:12]addClip];
      [color(0x1b2434)setFill];NSRectFill(card);
      cover(images[index],NSMakeRect(x,y,352,142));
      text(item[@"name"],NSMakeRect(x+12,y+144,328,19),14,0xf0f4fb,YES,NSTextAlignmentLeft);
      text(item[@"category"],NSMakeRect(x+12,y+163,328,15),11,0x9daec6,NO,NSTextAlignmentLeft);
      [NSGraphicsContext restoreGraphicsState];
    }
    text(@"OK apply  ·  BACK cancel",NSMakeRect(64,693,560,22),14,0xaebdd3,NO,NSTextAlignmentLeft);
    // The runtime masks this entire right-footer rectangle with #101724 during
    // normal browsing, and reveals it after an apply failure. No extra texture.
    text(@"Could not apply. Choose another wallpaper.",NSMakeRect(650,682,620,38),
        14,0xffd0d0,NO,NSTextAlignmentLeft);
    end();
    NSData *rgb=opaqueRGB(b);
    NSString *path=[output stringByAppendingPathComponent:[NSString stringWithFormat:@"page-%lu.rgb",(unsigned long)page]];
    require([rgb writeToFile:path options:NSDataWritingWithoutOverwriting error:NULL],@"Cannot write fresh RGB page");
  }}
  printf("Prepared %lu opaque RGB wallpaper pages\n",(unsigned long)pageCount);
  return 0;
}}
