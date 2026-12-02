// ARC; input: filename, url, size, hashes.{sha512|sha1} (or Mojang's top-level sha1).
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include <sys/stdio.h>
#include <unistd.h>

static BOOL NCLRCSURL(NSURL *u, BOOL version) {
    NSString *s=u.absoluteString;
    if (!s || ![s.lowercaseString hasPrefix:@"https://"] || u.baseURL || u.user || u.password || u.fragment ||
        [s containsString:@"\\"] || [s rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location!=NSNotFound) return NO;
    // Match the literal authority too: no escaped host, userinfo, empty port or alternate port spelling.
    NSString *rest=[s substringFromIndex:8]; NSRange slash=[rest rangeOfString:@"/"];
    if (slash.location==NSNotFound || slash.location+1>=rest.length) return NO;
    NSString *authority=[[rest substringToIndex:slash.location] lowercaseString];
    NSArray *hosts=version?@[@"piston-data.mojang.com",@"launcher.mojang.com"]:@[@"cdn.modrinth.com"];
    for (NSString *h in hosts) if ([u.host.lowercaseString isEqual:h] &&
        ([authority isEqual:h] || [authority isEqual:[h stringByAppendingString:@":443"]])) return YES;
    return NO;
}
static int NCLRCSDirectory(int parent,const char *leaf) {
    if (mkdirat(parent,leaf,0700)<0 && errno!=EEXIST) return -1;
    return openat(parent,leaf,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
@interface NCLRCatalogTransfer : NSObject <NSURLSessionDataDelegate> {
@public
    BOOL version, accepted; int fd,dir,tmpdir;
    NSString *name,*kindID,*stage,*hash,*failure; NSUInteger expected,received;
    NSTimeInterval last; CC_SHA512_CTX sha512; CC_SHA1_CTX sha1; void (^done)(NSString *);
}
@end
@implementation NCLRCatalogTransfer
- (instancetype)init { if ((self=[super init])) fd=dir=tmpdir=-1; return self; }
- (void)finish:(NSString *)error {
    if (fd>=0) { close(fd); fd=-1; }
    if (stage) { unlinkat(tmpdir,stage.UTF8String,0); stage=nil; }
    if (tmpdir>=0) { close(tmpdir); tmpdir=-1; } if (dir>=0) { close(dir); dir=-1; }
    void (^cb)(NSString *)=done; done=nil; if (cb) dispatch_async(dispatch_get_main_queue(),^{ cb(error); });
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t willPerformHTTPRedirection:(NSHTTPURLResponse *)r newRequest:(NSURLRequest *)req completionHandler:(void (^)(NSURLRequest *))reply {
    if (!failure && NCLRCSURL(req.URL,version)) reply(req);
    else { failure=@"下载重定向到了未经允许的地址。"; reply(nil); }
}
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveResponse:(NSURLResponse *)r completionHandler:(void (^)(NSURLSessionResponseDisposition))reply {
    if (!failure && (![r isKindOfClass:NSHTTPURLResponse.class] || ((NSHTTPURLResponse *)r).statusCode!=200 || !NCLRCSURL(r.URL,version))) failure=@"来源或服务器响应无效，未保存文件。";
    if (!failure && r.expectedContentLength>=0 && r.expectedContentLength!=(int64_t)expected) failure=@"服务器返回的大小与目录记录不符。";
    accepted=!failure; reply(accepted?NSURLSessionResponseAllow:NSURLSessionResponseCancel);
}
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveData:(NSData *)data {
    if (failure) return;
    NSUInteger n=data.length; if (!accepted || n>expected-received) { failure=@"下载数据无效或超过声明大小。"; [t cancel]; return; }
    const unsigned char *p=data.bytes; for (NSUInteger off=0;off<n;) {
        ssize_t w=write(fd,p+off,n-off); if (w<0 && errno==EINTR) continue;
        if (w<=0) { failure=@"无法写入临时文件，请检查可用空间。"; [t cancel]; return; } off+=w;
    }
    if (version) CC_SHA1_Update(&sha1,p,(CC_LONG)n); else CC_SHA512_Update(&sha512,p,(CC_LONG)n);
    received+=n; NSTimeInterval now=NSProcessInfo.processInfo.systemUptime;
    if (now-last>=0.5 || received==expected) {
        last=now; NSDictionary *info=@{@"filename":name,@"kind":kindID,@"received":@(received),@"expected":@(expected)};
        dispatch_async(dispatch_get_main_queue(),^{ [[NSNotificationCenter defaultCenter] postNotificationName:@"NCLRCatalogSaveProgress" object:self userInfo:info]; });
    }
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t didCompleteWithError:(NSError *)error {
    if (!failure && error) failure=@"下载中断，请检查网络后重试。";
    if (!failure && (!accepted || received!=expected)) failure=@"文件下载不完整，未保存。";
    if (!failure) { unsigned char raw[CC_SHA512_DIGEST_LENGTH];
        if (version) CC_SHA1_Final(raw,&sha1); else CC_SHA512_Final(raw,&sha512);
        NSMutableString *hex=[NSMutableString string]; for (NSUInteger i=0;i<(version?CC_SHA1_DIGEST_LENGTH:CC_SHA512_DIGEST_LENGTH);++i) [hex appendFormat:@"%02x",(unsigned)raw[i]];
        if (![hex isEqual:hash]) failure=version?@"SHA-1 校验失败，未保存。":@"SHA-512 校验失败，未保存。";
    }
    if (!failure && fsync(fd)<0) failure=@"写入磁盘失败，请检查可用空间。";
    if (fd>=0) { int rc=close(fd); fd=-1; if (rc<0 && !failure) failure=@"无法完成磁盘写入。"; }
    if (!failure) {
        if (renameatx_np(tmpdir,stage.UTF8String,dir,name.fileSystemRepresentation,RENAME_EXCL)==0) stage=nil;
        else failure=errno==EEXIST?@"已有同名文件，原文件未被覆盖。":@"无法保存到下载目录，原文件未被覆盖。";
    }
    [self finish:failure]; [s finishTasksAndInvalidate];
}
@end

static void NCLRCatalogSave(NSDictionary *file,NSString *kind,void (^completion)(NSString *error)) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        NCLRCatalogTransfer *t=[NCLRCatalogTransfer new]; t->done=[completion copy];
        if (![file isKindOfClass:NSDictionary.class] || ![@[@"mods",@"modpacks",@"versions"] containsObject:kind]) { [t finish:@"下载分类或文件记录无效。"]; return; }
        t->kindID=[kind copy]; t->version=[kind isEqual:@"versions"];
        id n=file[@"filename"],url=file[@"url"],size=file[@"size"],hashes=file[@"hashes"];
        NSString *ext=[kind isEqual:@"modpacks"]?@"mrpack":@"jar";
        NSCharacterSet *bad=[NSCharacterSet characterSetWithCharactersInString:@"/\\:*?\"<>|"];
        if (![n isKindOfClass:NSString.class] || ![n length] || [n lengthOfBytesUsingEncoding:NSUTF8StringEncoding]>240 ||
            ![n fileSystemRepresentation] || [n hasPrefix:@"."] || [n hasPrefix:@" "] || [n rangeOfCharacterFromSet:bad].location!=NSNotFound ||
            [n rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location!=NSNotFound || ![[[n pathExtension] lowercaseString] isEqual:ext]) {
            [t finish:[NSString stringWithFormat:@"文件名无效，或不属于 .%@ 分类。",ext]]; return;
        }
        NSURL *u=[url isKindOfClass:NSString.class]?[NSURL URLWithString:url]:nil;
        if (!NCLRCSURL(u,t->version)) { [t finish:@"下载地址不是该分类允许的官方 HTTPS 来源。"]; return; }
        double sz=[size isKindOfClass:NSNumber.class]?[size doubleValue]:0;
        if (!isfinite(sz) || sz<1 || sz>512u*1024u*1024u || floor(sz)!=sz || CFGetTypeID((__bridge CFTypeRef)size)==CFBooleanGetTypeID()) { [t finish:@"声明大小无效或超过 512 MiB 上限。"]; return; }
        NSString *key=t->version?@"sha1":@"sha512"; id h=[hashes isKindOfClass:NSDictionary.class]?hashes[key]:nil;
        if (!h && t->version) h=file[@"sha1"];
        if (![h isKindOfClass:NSString.class] || [h length]!=(t->version?40:128) || [h rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"] invertedSet]].location!=NSNotFound) { [t finish:@"缺少有效的官方文件摘要，不能验证下载。"]; return; }
        t->name=[n copy]; t->hash=[h lowercaseString]; t->expected=(NSUInteger)sz;
        NSURL *docs=[NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
        int root=docs?open(docs.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC):-1;
        int downloads=root<0?-1:NCLRCSDirectory(root,"Downloads"); if (root>=0) close(root);
        if (downloads>=0) { t->dir=NCLRCSDirectory(downloads,t->kindID.UTF8String); close(downloads); }
        if (t->dir<0) { [t finish:@"无法安全打开分类下载目录。"]; return; }
        t->tmpdir=open(NSTemporaryDirectory().fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        NSString *stage=[@"nclr-catalog-" stringByAppendingString:NSUUID.UUID.UUIDString];
        t->fd=openat(t->tmpdir,stage.UTF8String,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if (t->fd<0) { [t finish:@"无法创建私有临时文件。"]; return; } t->stage=stage;
        if (t->version) CC_SHA1_Init(&t->sha1); else CC_SHA512_Init(&t->sha512);
        NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
        cfg.URLCache=nil; cfg.HTTPCookieStorage=nil; cfg.URLCredentialStorage=nil; cfg.timeoutIntervalForRequest=30; cfg.timeoutIntervalForResource=1800;
        NSURLSession *s=[NSURLSession sessionWithConfiguration:cfg delegate:t delegateQueue:nil];
        NSMutableURLRequest *r=[NSMutableURLRequest requestWithURL:u]; [r setValue:@"identity" forHTTPHeaderField:@"Accept-Encoding"];
        [[s dataTaskWithRequest:r] resume];
    });
}
