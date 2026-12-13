/* main.m - AquaCloudDisk の起動（NIB を使わず、画面はすべてコードで組み立てる） */
#import <Cocoa/Cocoa.h>
#import "AQController.h"

int main(int argc, const char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    AQController *c = [[AQController alloc] init];
    [NSApplication sharedApplication];
    [NSApp setDelegate:c];
    [NSApp run];
    [pool release];
    return 0;
}
