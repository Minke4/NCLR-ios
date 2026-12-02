// Included once at file scope in the ARC launcher. No archive entries are installed separately.
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <math.h>
#include <zlib.h>

static const NSUInteger RPMaxZip = 128u << 20;
static BOOL RPURL(NSURL *u) {
    return u && [u.scheme.lowercaseString isEqual:@"https"] &&
        [u.host.lowercaseString isEqual:@"cdn.modrinth.com"] && !u.user && !u.password &&
        (!u.port || [u.port isEqual:@443]) && !u.fragment;
}
static BOOL RPComponent(NSString *s) {
    static NSCharacterSet *bad; static dispatch_once_t once;
    dispatch_once(&once, ^{ NSMutableCharacterSet *set = [NSCharacterSet.controlCharacterSet mutableCopy];
        [set addCharactersInString:@"/\\:*?\"<>|"]; bad = [set copy]; });
    return s.length && [s lengthOfBytesUsingEncoding:NSUTF8StringEncoding] <= 240 &&
        ![s hasPrefix:@"."] && ![s hasSuffix:@"."] && ![s hasPrefix:@" "] && ![s hasSuffix:@" "] &&
        [s rangeOfCharacterFromSet:bad].location == NSNotFound;
}
static uint32_t RP16(const Byte *b) { return b[0] | ((uint32_t)b[1]<<8); }
static uint32_t RP32(const Byte *b) { return RP16(b) | (RP16(b+2)<<16); }
// Ignore only well-known non-path metadata. In particular no ZIP64, Unicode path overrides or links.
static BOOL RPExtras(const Byte *b, NSUInteger n) {
    while (n >= 4) { unsigned tag=RP16(b), size=RP16(b+2);
        if (size>n-4 || (tag!=0x5455 && tag!=0x7875 && tag!=0x000a && tag!=0xcafe)) return NO;
        b+=4+size; n-=4+size;
    } return n==0;
}
// Public system libz is loaded on demand; the existing launcher link line needs no changes.
static __typeof__(&inflateInit2_) RPInit;
static __typeof__(&inflate) RPInflate;
static __typeof__(&inflateEnd) RPEnd;
static __typeof__(&crc32) RPCRC;
static BOOL RPVerifyMember(const Byte *src, unsigned cs, unsigned us, unsigned method, unsigned crc, BOOL meta) {
    static dispatch_once_t once; dispatch_once(&once, ^{
        void *h=dlopen("/usr/lib/libz.1.dylib", RTLD_LOCAL|RTLD_LAZY);
        if (h) { RPInit=dlsym(h,"inflateInit2_"); RPInflate=dlsym(h,"inflate");
            RPEnd=dlsym(h,"inflateEnd"); RPCRC=dlsym(h,"crc32"); }
    });
    if (!RPInit || !RPInflate || !RPEnd || !RPCRC || (meta && (!us || us>262144))) return NO;
    Byte scratch[32768], prefix[4]={0}; unsigned seen=0; uLong sum=0;
    NSMutableData *json=meta ? [NSMutableData dataWithCapacity:us] : nil;
    z_stream z={0}; BOOL ok=NO;
    if (method && RPInit(&z,-MAX_WBITS,ZLIB_VERSION,sizeof(z))!=Z_OK) return NO;
    z.next_in=(Bytef *)src; z.avail_in=cs;
    for (;;) {
        unsigned len; const Byte *data; BOOL last;
        if (method) { z.next_out=scratch; z.avail_out=sizeof(scratch);
            int rc=RPInflate(&z,Z_NO_FLUSH); last=rc==Z_STREAM_END;
            len=sizeof(scratch)-z.avail_out; data=scratch;
            if ((!last && (rc!=Z_OK || !len)) || (last && z.avail_in)) break;
        } else { len=cs; data=src; last=YES; }
        if (len>us-seen) break;
        if (seen<4) memcpy(prefix+seen,data,MIN(len,4-seen));
        sum=RPCRC(sum,data,len); [json appendBytes:data length:len]; seen+=len;
        if (last) { ok=seen==us && sum==crc; break; }
    }
    if (method) RPEnd(&z);
    if (!ok || !memcmp(prefix,"PK\003\004",4) || !memcmp(prefix,"\xca\xfe\xba\xbe",4)) return NO;
    if (!meta) return YES;
    id obj=[NSJSONSerialization JSONObjectWithData:json options:0 error:nil];
    return [obj isKindOfClass:NSDictionary.class] && [obj[@"pack"] isKindOfClass:NSDictionary.class];
}
static BOOL RPCheck(const Byte *b, NSUInteger n) {
    if (n<22 || n>RPMaxZip) return NO;
    NSUInteger end=n-22, floor=n>65557 ? n-65557 : 0;
    while (RP32(b+end)!=0x06054b50 || RP16(b+end+20)!=n-end-22) {
        if (end==floor) return NO; --end;
    }
    const Byte *e=b+end; unsigned count=RP16(e+10), cd=RP32(e+16);
    if (RP32(e+4) || !count || count>12000 || RP16(e+8)!=count || cd>end ||
        end-cd!=RP32(e+12) || end-cd>(8u<<20)) return NO;
    NSUInteger p=cd; uint64_t expanded=0, compressed=0; BOOL gotMeta=NO;
    NSMutableDictionary *nodes=[NSMutableDictionary dictionary]; NSMutableSet *explicit=[NSMutableSet set];
    NSMutableArray<NSValue *> *spans=[NSMutableArray arrayWithCapacity:count];
    for (unsigned i=0;i<count;i++) @autoreleasepool {
        if (end-p<46 || RP32(b+p)!=0x02014b50) return NO;
        const Byte *c=b+p; unsigned nl=RP16(c+28), xl=RP16(c+30), cl=RP16(c+32), flags=RP16(c+8), m=RP16(c+10);
        unsigned cs=RP32(c+20), us=RP32(c+24), crc=RP32(c+16), off=RP32(c+42), attr=RP32(c+38);
        p+=46; if (!nl || nl>768 || nl+xl+cl>end-p || !RPExtras(b+p+nl,xl)) return NO;
        if (RP16(c+34) || (m!=0 && m!=8) || (flags & ~(0x808u|(m==8?6u:0u))) || (!m && cs!=us) ||
            us>(64u<<20) || (compressed+=cs)>cd || us>1048576ull+250ull*cs || (expanded+=us)>(512u<<20)) return NO;
        NSString *name=[[NSString alloc] initWithBytes:b+p length:nl encoding:NSUTF8StringEncoding];
        if (!name || (!(flags&0x800) && ![name canBeConvertedToEncoding:NSASCIIStringEncoding])) return NO;
        BOOL dir=[name hasSuffix:@"/"]; if (dir) name=[name substringToIndex:name.length-1];
        unsigned type=(attr>>16)&S_IFMT;
        if ((type && type!=(dir?S_IFDIR:S_IFREG)) || (attr&8) || ((attr&16) && !dir) || (dir && us)) return NO;
        NSArray *parts=[name componentsSeparatedByString:@"/"]; if (parts.count>24) return NO;
        NSString *key=@"";
        for (NSUInteger j=0;j<parts.count;j++) { NSString *part=parts[j]; if (!RPComponent(part)) return NO;
            NSString *k=part.lowercaseString.precomposedStringWithCanonicalMapping;
            if ([@[@"meta-inf",@"fabric.mod.json",@"quilt.mod.json",@"mcmod.info",@"plugin.yml"] containsObject:k] ||
                [@[@"jar",@"class",@"dex",@"so",@"dll",@"dylib",@"exe",@"zip"] containsObject:k.pathExtension]) return NO;
            key=[key stringByAppendingFormat:@"/%@",k]; BOOL folder=j+1<parts.count || dir;
            if (nodes[key] && [nodes[key] boolValue]!=folder) return NO;
            nodes[key]=@(folder); if (nodes.count>24000) return NO;
        }
        if ([explicit containsObject:key]) return NO; [explicit addObject:key];
        BOOL meta=!dir && [name isEqualToString:@"pack.mcmeta"]; gotMeta|=meta;
        if (off>cd || cd-off<30 || RP32(b+off)!=0x04034b50) return NO;
        const Byte *l=b+off; unsigned lx=RP16(l+28); NSUInteger data=off+30;
        if (RP16(l+6)!=flags || RP16(l+8)!=m || RP16(l+26)!=nl || nl+lx>cd-data ||
            memcmp(b+data,b+p,nl) || !RPExtras(b+data+nl,lx)) return NO;
        data+=nl+lx; if (cs>cd-data) return NO;
        NSUInteger next=data+cs; unsigned lc=RP32(l+14),ls=RP32(l+18),lu=RP32(l+22);
        if (flags&8) { if ((lc && lc!=crc)||(ls && ls!=cs)||(lu && lu!=us)) return NO;
            if (cd-next>=4 && RP32(b+next)==0x08074b50) next+=4;
            if (cd-next<12 || RP32(b+next)!=crc || RP32(b+next+4)!=cs || RP32(b+next+8)!=us) return NO;
            next+=12;
        } else if (lc!=crc || ls!=cs || lu!=us) return NO;
        [spans addObject:[NSValue valueWithRange:NSMakeRange(off,next-off)]];
        if (!RPVerifyMember(b+data,cs,us,m,crc,meta)) return NO;
        p+=nl+xl+cl;
    }
    if (!gotMeta || p!=end) return NO;
    [spans sortUsingComparator:^NSComparisonResult(NSValue *a, NSValue *v){
        NSUInteger x=a.rangeValue.location,y=v.rangeValue.location;
        return x<y?NSOrderedAscending:x>y?NSOrderedDescending:NSOrderedSame;
    }]; NSUInteger tail=0;
    for (NSValue *v in spans) { NSRange r=v.rangeValue; if (r.location!=tail) return NO; tail=NSMaxRange(r); }
    return tail==cd;
}

#include <sys/stdio.h>
@interface NCLRRPTransfer : NSObject <NSURLSessionDataDelegate> {
@public
    NSString *filename, *digest, *stage, *failure;
    NSUInteger expected, received; int fd, dest;
    CC_SHA512_CTX sha; void (^done)(NSString *);
}
@end
@implementation NCLRRPTransfer
- (instancetype)init { if ((self=[super init])) { fd=dest=-1; } return self; }
- (void)finish:(NSString *)message {
    if (!done) return;
    if (fd>=0) { close(fd); fd=-1; }
    if (stage) { unlink(stage.fileSystemRepresentation); stage=nil; }
    if (dest>=0) { close(dest); dest=-1; }
    void (^callback)(NSString *)=done; done=nil;
    dispatch_async(dispatch_get_main_queue(), ^{ callback(message); });
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request completionHandler:(void (^)(NSURLRequest *))handler {
    if (RPURL(request.URL)) handler(request);
    else { failure=@"下载重定向到了不受信任的地址。"; handler(nil); }
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveResponse:(NSURLResponse *)response completionHandler:(void (^)(NSURLSessionResponseDisposition))handler {
    if (!failure && (![response isKindOfClass:NSHTTPURLResponse.class] || !RPURL(response.URL) ||
        ((NSHTTPURLResponse *)response).statusCode!=200)) failure=@"Modrinth 未返回完整的资源包。";
    if (!failure && response.expectedContentLength>=0 && response.expectedContentLength!=(int64_t)expected)
        failure=@"下载大小与 Modrinth 记录不符。";
    handler(failure?NSURLSessionResponseCancel:NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data {
    if (failure) return;
    NSUInteger n=data.length; if (n>expected-received) { failure=@"下载超过了声明的大小。"; [task cancel]; return; }
    const Byte *p=data.bytes; for (NSUInteger pos=0;pos<n;) {
        ssize_t w=write(fd,p+pos,n-pos); if (w<0 && errno==EINTR) continue;
        if (w<=0) { failure=@"无法写入临时文件，请检查可用空间。"; [task cancel]; return; } pos+=w;
    }
    CC_SHA512_Update(&sha,p,(CC_LONG)n); received+=n;
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    if (!failure && error) failure=@"下载失败，请检查网络后重试。";
    if (!failure && received!=expected) failure=@"资源包下载不完整。";
    if (!failure) { unsigned char raw[CC_SHA512_DIGEST_LENGTH]; CC_SHA512_Final(raw,&sha);
        NSMutableString *hex=[NSMutableString stringWithCapacity:128];
        for (unsigned i=0;i<sizeof(raw);i++) [hex appendFormat:@"%02x",(unsigned)raw[i]];
        if (![hex isEqualToString:digest]) failure=@"SHA-512 校验失败，资源包未安装。";
    }
    if (!failure) { void *map=mmap(NULL,expected,PROT_READ,MAP_PRIVATE,fd,0);
        if (map==MAP_FAILED) failure=@"无法读取临时文件。";
        else { BOOL valid=RPCheck(map,expected); munmap(map,expected);
            if (!valid) failure=@"不是受支持的安全资源包 ZIP：请检查根目录 pack.mcmeta、文件路径及压缩格式。"; }
    }
    if (!failure && fsync(fd)) failure=@"保存失败，请检查可用空间。";
    if (!failure) {
        if (renameatx_np(AT_FDCWD,stage.fileSystemRepresentation,dest,filename.fileSystemRepresentation,RENAME_EXCL)==0) stage=nil;
        else failure=errno==EEXIST?@"已存在同名资源包，未覆盖。":@"无法将资源包保存到目标目录。";
    }
    [self finish:failure]; [session finishTasksAndInvalidate];
}
@end

// directory is the trusted, app-selected absolute resourcepacks path (its parent exists).
static void NCLRInstallResourcePack(NSDictionary *file, NSString *directory, void (^completion)(NSString *error)) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{
        NCLRRPTransfer *t=[NCLRRPTransfer new]; t->done=[completion copy];
        if (![file isKindOfClass:NSDictionary.class]) { [t finish:@"缺少 Modrinth 文件信息。"]; return; }
        id name=file[@"filename"], size=file[@"size"], url=file[@"url"], hashes=file[@"hashes"];
        id hash=[hashes isKindOfClass:NSDictionary.class]?hashes[@"sha512"]:nil;
        if (![name isKindOfClass:NSString.class] || !RPComponent(name) || ![[[name pathExtension] lowercaseString] isEqual:@"zip"]) {
            [t finish:@"文件名不安全，或文件不是 .zip 资源包。"]; return; }
        NSURL *u=[url isKindOfClass:NSString.class]?[NSURL URLWithString:url]:nil;
        if (!RPURL(u)) { [t finish:@"仅允许通过 HTTPS 从 cdn.modrinth.com 下载。"]; return; }
        double sz=[size isKindOfClass:NSNumber.class]?[size doubleValue]:0;
        if (!isfinite(sz) || sz<22 || sz>RPMaxZip || sz!=floor(sz)) { [t finish:@"文件大小无效或超过 128 MiB 上限。"]; return; }
        if (![hash isKindOfClass:NSString.class] || [hash length]!=128 ||
            [hash rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"] invertedSet]].location!=NSNotFound) {
            [t finish:@"缺少有效的 Modrinth SHA-512 校验值。"]; return; }
        if (!directory.isAbsolutePath || !directory.fileSystemRepresentation) { [t finish:@"目标目录无效。"]; return; }
        const char *dir=directory.fileSystemRepresentation;
        if ((mkdir(dir,0700) && errno!=EEXIST) || (t->dest=open(dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC))<0) {
            [t finish:@"无法打开资源包目录。"]; return; }
        t->filename=[name copy]; t->digest=[hash lowercaseString]; t->expected=(NSUInteger)sz;
        NSString *tmp=[NSTemporaryDirectory() stringByAppendingPathComponent:[@"nclr-pack-" stringByAppendingString:NSUUID.UUID.UUIDString]];
        t->fd=open(tmp.fileSystemRepresentation,O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if (t->fd<0) { [t finish:@"无法创建下载临时文件。"]; return; } t->stage=tmp;
        CC_SHA512_Init(&t->sha);
        NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
        cfg.URLCache=nil; cfg.HTTPCookieStorage=nil; cfg.URLCredentialStorage=nil; cfg.timeoutIntervalForRequest=30; cfg.timeoutIntervalForResource=300;
        NSURLSession *s=[NSURLSession sessionWithConfiguration:cfg delegate:t delegateQueue:nil];
        NSMutableURLRequest *r=[NSMutableURLRequest requestWithURL:u]; [r setValue:@"identity" forHTTPHeaderField:@"Accept-Encoding"];
        [[s dataTaskWithRequest:r] resume];
    });
}
