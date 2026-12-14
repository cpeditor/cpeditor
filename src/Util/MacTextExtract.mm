/*
 * Copyright (C) 2019-2026 CP Editor contributors
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// macOS only (Objective-C++): PDF text with PDFKit, image text with Vision. Built with ARC.

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <PDFKit/PDFKit.h>
#import <Security/Security.h>
#import <Vision/Vision.h>

#include "Util/MacTextExtract.hpp"
#include <QStringList>
#include <algorithm>

namespace Util
{
bool extractPdfText(const QString &path, QString *fullText, QList<QPair<QString, QString>> *columnSamples,
                    QString *error)
{
    @autoreleasepool
    {
        NSURL *url = [NSURL fileURLWithPath:path.toNSString()];
        PDFDocument *doc = [[PDFDocument alloc] initWithURL:url];
        if (doc == nil)
        {
            *error = QStringLiteral("The PDF could not be opened.");
            return false;
        }

        QStringList pages;
        for (NSInteger i = 0; i < doc.pageCount; ++i)
        {
            NSString *text = [doc pageAtIndex:i].string;
            if (text != nil)
                pages.push_back(QString::fromNSString(text));
        }
        *fullText = pages.join('\n');

        // Samples printed side by side: find a header on the left and one on the same line to its right,
        // then read each column separately (PDF text would otherwise mix the two columns)
        NSArray<NSArray<NSString *> *> *headerPairs = @[
            @[ @"Sample Input", @"Sample Output" ], @[ @"standard input", @"standard output" ],
            @[ @"Example Input", @"Example Output" ], @[ @"Input", @"Output" ]
        ];
        for (NSArray<NSString *> *pair in headerPairs)
        {
            NSArray<PDFSelection *> *inputs = [doc findString:pair[0] withOptions:NSCaseInsensitiveSearch];
            NSArray<PDFSelection *> *outputs = [doc findString:pair[1] withOptions:NSCaseInsensitiveSearch];
            for (PDFSelection *inSel in inputs)
            {
                PDFPage *page = inSel.pages.firstObject;
                if (page == nil)
                    continue;
                const NSRect ib = [inSel boundsForPage:page];
                PDFSelection *match = nil;
                NSRect ob = NSZeroRect;
                for (PDFSelection *outSel in outputs)
                {
                    if (outSel.pages.firstObject != page)
                        continue;
                    const NSRect r = [outSel boundsForPage:page];
                    if (fabs(NSMidY(r) - NSMidY(ib)) < MAX(ib.size.height, 4.0) && NSMinX(r) > NSMaxX(ib) + 20)
                    {
                        match = outSel;
                        ob = r;
                        break;
                    }
                }
                if (match == nil)
                    continue;

                const NSRect box = [page boundsForBox:kPDFDisplayBoxCropBox];
                const CGFloat split = NSMinX(ob) - 4;
                const CGFloat top = MIN(NSMinY(ib), NSMinY(ob)) - 1; // PDF y grows upwards
                // Stop at the next pair of headers below this one on the same page
                CGFloat bottom = NSMinY(box);
                for (PDFSelection *other in inputs)
                {
                    if (other == inSel || other.pages.firstObject != page)
                        continue;
                    const NSRect r = [other boundsForPage:page];
                    if (NSMaxY(r) < top && NSMaxY(r) > bottom)
                        bottom = NSMaxY(r) + 1;
                }
                if (top <= bottom)
                    continue;

                const NSRect leftRect = NSMakeRect(NSMinX(box), bottom, split - NSMinX(box), top - bottom);
                const NSRect rightRect = NSMakeRect(split, bottom, NSMaxX(box) - split, top - bottom);
                NSString *left = [page selectionForRect:leftRect].string ?: @"";
                NSString *right = [page selectionForRect:rightRect].string ?: @"";
                columnSamples->push_back({QString::fromNSString(left), QString::fromNSString(right)});
            }
            if (!columnSamples->isEmpty())
                break; // the most specific header names won
        }
        return true;
    }
}

bool extractImageText(const QString &path, QList<TextLine> *lines, QString *error)
{
    @autoreleasepool
    {
        NSURL *url = [NSURL fileURLWithPath:path.toNSString()];
        CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
        if (source == nullptr)
        {
            *error = QStringLiteral("The image could not be opened.");
            return false;
        }
        CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
        CFRelease(source);
        if (image == nullptr)
        {
            *error = QStringLiteral("The image could not be read.");
            return false;
        }

        VNRecognizeTextRequest *request = [[VNRecognizeTextRequest alloc] init];
        request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
        request.usesLanguageCorrection = NO; // keep numbers, symbols and code exactly as printed

        VNImageRequestHandler *handler = [[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
        NSError *visionError = nil;
        const BOOL ok = [handler performRequests:@[ request ] error:&visionError];
        CGImageRelease(image);
        if (!ok)
        {
            *error = QString::fromNSString(visionError.localizedDescription ?: @"Text recognition failed.");
            return false;
        }

        for (VNRecognizedTextObservation *observation in request.results)
        {
            VNRecognizedText *best = [observation topCandidates:1].firstObject;
            if (best == nil)
                continue;
            const CGRect b = observation.boundingBox; // 0..1, origin at the bottom left
            TextLine line;
            line.text = QString::fromNSString(best.string);
            line.left = b.origin.x;
            line.right = b.origin.x + b.size.width;
            line.top = 1.0 - (b.origin.y + b.size.height);
            line.bottom = 1.0 - b.origin.y;
            lines->push_back(line);
        }
        return true;
    }
}
bool renderPdfPage(const QString &path, int page, int maxWidth, QByteArray *png, QString *error)
{
    @autoreleasepool
    {
        PDFDocument *document = [[PDFDocument alloc] initWithURL:[NSURL fileURLWithPath:path.toNSString()]];
        if (document == nil || page < 0 || static_cast<NSUInteger>(page) >= document.pageCount)
        {
            *error = QStringLiteral("Could not open the PDF page.");
            return false;
        }
        PDFPage *pdfPage = [document pageAtIndex:page];
        const NSRect box = [pdfPage boundsForBox:kPDFDisplayBoxMediaBox];
        const CGFloat scale = std::min<CGFloat>(2.5, maxWidth / std::max<CGFloat>(1, box.size.width));
        const size_t width = static_cast<size_t>(box.size.width * scale);
        const size_t height = static_cast<size_t>(box.size.height * scale);

        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef context =
            CGBitmapContextCreate(nullptr, width, height, 8, 0, space, kCGImageAlphaPremultipliedLast);
        CGColorSpaceRelease(space);
        if (context == nullptr)
        {
            *error = QStringLiteral("Could not draw the PDF page.");
            return false;
        }
        CGContextSetRGBFillColor(context, 1, 1, 1, 1);
        CGContextFillRect(context, CGRectMake(0, 0, width, height));
        CGContextScaleCTM(context, scale, scale);
        [pdfPage drawWithBox:kPDFDisplayBoxMediaBox toContext:context];
        CGImageRef image = CGBitmapContextCreateImage(context);
        CGContextRelease(context);

        NSMutableData *data = [NSMutableData data];
        CGImageDestinationRef destination =
            CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data, CFSTR("public.png"), 1, nullptr);
        bool ok = false;
        if (destination != nullptr && image != nullptr)
        {
            CGImageDestinationAddImage(destination, image, nullptr);
            ok = CGImageDestinationFinalize(destination);
        }
        if (destination != nullptr)
            CFRelease(destination);
        if (image != nullptr)
            CGImageRelease(image);
        if (!ok)
        {
            *error = QStringLiteral("Could not save the PDF page as a picture.");
            return false;
        }
        *png = QByteArray(static_cast<const char *>(data.bytes), static_cast<int>(data.length));
        return true;
    }
}

namespace
{
NSMutableDictionary *keychainQuery(const QString &service, const QString &account)
{
    NSMutableDictionary *query = [NSMutableDictionary dictionary];
    query[(__bridge id)kSecClass] = (__bridge id)kSecClassGenericPassword;
    query[(__bridge id)kSecAttrService] = service.toNSString();
    query[(__bridge id)kSecAttrAccount] = account.toNSString();
    return query;
}
} // namespace

QString keychainGet(const QString &service, const QString &account)
{
    @autoreleasepool
    {
        NSMutableDictionary *query = keychainQuery(service, account);
        query[(__bridge id)kSecReturnData] = @YES;
        query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
        CFTypeRef result = nullptr;
        if (SecItemCopyMatching((__bridge CFDictionaryRef)query, &result) != errSecSuccess || result == nullptr)
            return QString();
        NSData *data = (__bridge_transfer NSData *)result;
        return QString::fromUtf8(static_cast<const char *>(data.bytes), static_cast<int>(data.length));
    }
}

bool keychainSet(const QString &service, const QString &account, const QString &secret)
{
    @autoreleasepool
    {
        const QByteArray bytes = secret.toUtf8();
        NSData *data = [NSData dataWithBytes:bytes.constData() length:static_cast<NSUInteger>(bytes.size())];
        NSMutableDictionary *query = keychainQuery(service, account);
        NSDictionary *update = @{(__bridge id)kSecValueData : data};
        OSStatus status = SecItemUpdate((__bridge CFDictionaryRef)query, (__bridge CFDictionaryRef)update);
        if (status == errSecItemNotFound)
        {
            query[(__bridge id)kSecValueData] = data;
            query[(__bridge id)kSecAttrLabel] = service.toNSString();
            status = SecItemAdd((__bridge CFDictionaryRef)query, nullptr);
        }
        return status == errSecSuccess;
    }
}

bool keychainRemove(const QString &service, const QString &account)
{
    @autoreleasepool
    {
        const OSStatus status = SecItemDelete((__bridge CFDictionaryRef)keychainQuery(service, account));
        return status == errSecSuccess || status == errSecItemNotFound;
    }
}

PowerActivity::PowerActivity(const char *reason)
{
    @autoreleasepool
    {
        id<NSObject> activity = [[NSProcessInfo processInfo]
            beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
                              reason:[NSString stringWithUTF8String:reason]];
        token = (__bridge_retained void *)activity;
    }
}

PowerActivity::~PowerActivity()
{
    if (token != nullptr)
    {
        @autoreleasepool
        {
            id<NSObject> activity = (__bridge_transfer id<NSObject>)token;
            [[NSProcessInfo processInfo] endActivity:activity];
        }
    }
}
} // namespace Util
