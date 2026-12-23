/* AQCompat.h - PowerPC 版（Tiger の SDK）と Intel 版（64 ビット）の両方でビルドするための定義
 * Makefile が各ファイルの先頭に読み込ませる。Tiger の SDK には NSInteger が無い */
#ifndef AQCOMPAT_H
#define AQCOMPAT_H
#ifdef __OBJC__
#import <Cocoa/Cocoa.h>
#ifndef NSINTEGER_DEFINED
typedef int NSInteger;
typedef unsigned int NSUInteger;
#define NSINTEGER_DEFINED 1
#endif
#endif
#endif
