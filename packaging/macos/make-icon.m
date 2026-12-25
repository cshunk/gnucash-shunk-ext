/* Written 2026-12-24 for gnucash-shunk-ext. GPL, version 2 or later.
 * make-icon <gnucash-icon.svg> <folder.iconset>: GnuCash's icon with a purple "EXT" band, so that the
 * app isn't mistaken for the official GnuCash. */
#import <Cocoa/Cocoa.h>

int
main (int argc, char** argv)
{
    @autoreleasepool
    {
        NSImage* icon = [[NSImage alloc] initWithContentsOfFile: @(argv[1])];
        if (argc < 3 || !icon)
            return 1;
        for (NSNumber* number in @[@16, @32, @128, @256, @512])
            for (int scale = 1; scale <= 2; scale++)
            {
                int size = number.intValue * scale;
                NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes: NULL
                    pixelsWide: size pixelsHigh: size bitsPerSample: 8 samplesPerPixel: 4 hasAlpha: YES
                    isPlanar: NO colorSpaceName: NSCalibratedRGBColorSpace bytesPerRow: 0 bitsPerPixel: 0];
                NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep: rep];
                [icon drawInRect: NSMakeRect (0, 0, size, size)];
                NSRect band = NSMakeRect (0, 0, size, size * 0.3);
                [[NSColor colorWithCalibratedRed: 0.42 green: 0.18 blue: 0.65 alpha: 1] set];
                [[NSBezierPath bezierPathWithRoundedRect: band xRadius: size * 0.08 yRadius: size * 0.08] fill];
                NSDictionary* style = @{NSFontAttributeName: [NSFont boldSystemFontOfSize: size * 0.24],
                                        NSForegroundColorAttributeName: NSColor.whiteColor};
                NSSize text = [@"EXT" sizeWithAttributes: style];
                [@"EXT" drawAtPoint: NSMakePoint ((size - text.width) / 2, (band.size.height - text.height) / 2)
                      withAttributes: style];
                [NSGraphicsContext.currentContext flushGraphics];
                NSString* name = [NSString stringWithFormat: @"%s/icon_%dx%d%s.png", argv[2], number.intValue,
                                  number.intValue, scale == 2 ? "@2x" : ""];
                [[rep representationUsingType: NSBitmapImageFileTypePNG properties: @{}] writeToFile: name atomically: YES];
            }
    }
    return 0;
}
