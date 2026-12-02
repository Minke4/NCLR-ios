#import <UIKit/UIKit.h>
#import <Foundation/Foundation.h>

extern void NCLRInstallResourcePack(NSDictionary *, NSString *, void (^)(NSString *));

static NSString *MRText(id v) { return [v isKindOfClass:NSString.class] ? v : @""; }
static NSArray *MRArray(id v) { return [v isKindOfClass:NSArray.class] ? v : @[]; }
static NSDictionary *MRDict(id v) { return [v isKindOfClass:NSDictionary.class] ? v : @{}; }
static NSString *MRList(id v) {
    NSMutableArray *parts = [NSMutableArray array];
    for (id item in MRArray(v)) if (MRText(item).length) [parts addObject:item];
    return [parts componentsJoinedByString:@", "];
}
static NSURL *MRCDN(id v) {
    NSURLComponents *c = [NSURLComponents componentsWithString:MRText(v)];
    if (![c.scheme.lowercaseString isEqual:@"https"] || ![c.host.lowercaseString isEqual:@"cdn.modrinth.com"] || c.user != nil || c.password != nil || c.port != nil || ![c.path hasPrefix:@"/data/"]) return nil;
    return c.URL;
}
static BOOL MRValidFile(NSDictionary *f) {
    NSString *sha = MRText(MRDict(f[@"hashes"])[@"sha512"]);
    NSString *name = MRText(f[@"filename"]);
    NSCharacterSet *bad = [[NSCharacterSet characterSetWithCharactersInString:@"0123456789ABCDEFabcdef"] invertedSet];
    return [name.pathExtension.lowercaseString isEqual:@"zip"] && [name.lastPathComponent isEqual:name] && ![name containsString:@"\\"] && MRCDN(f[@"url"]) && sha.length == 128 && [sha rangeOfCharacterFromSet:bad].location == NSNotFound;
}
static NSURL *MRAPI(NSString *path, NSDictionary *args) {
    NSURLComponents *c = [NSURLComponents componentsWithString:@"https://api.modrinth.com/v2/"];
    c.path = [c.path stringByAppendingString:path];
    NSMutableArray *items = [NSMutableArray array];
    for (NSString *k in args) [items addObject:[NSURLQueryItem queryItemWithName:k value:args[k]]];
    if (items.count) c.queryItems = items;
    return c.URL;
}

// Each request owns an ephemeral session. Do not follow redirects to arbitrary image hosts.
@interface MRBrowserRequest : NSObject <NSURLSessionDataDelegate>
@property(nonatomic,strong) NSURLSession *session;
@property(nonatomic,strong) NSMutableData *bytes;
@property(nonatomic) NSUInteger limit;
@property(nonatomic,copy) NSString *problem;
@property(nonatomic,copy) void (^done)(NSData *, NSString *);
- (void)cancel;
@end
@implementation MRBrowserRequest
+ (instancetype)get:(NSURL *)url limit:(NSUInteger)limit done:(void (^)(NSData *, NSString *))done {
    MRBrowserRequest *r = [self new]; r.limit = limit; r.bytes = [NSMutableData data]; r.done = done;
    NSURLSessionConfiguration *cfg = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    cfg.timeoutIntervalForRequest = 20; cfg.timeoutIntervalForResource = 45;
    cfg.HTTPAdditionalHeaders = @{@"User-Agent":@"NCLR-Launcher/1.0 (Modrinth resource browser)"};
    r.session = [NSURLSession sessionWithConfiguration:cfg delegate:r delegateQueue:nil];
    [[r.session dataTaskWithURL:url] resume]; return r;
}
- (void)cancel { [self.session invalidateAndCancel]; }
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request completionHandler:(void (^)(NSURLRequest *))completion { completion(nil); }
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveResponse:(NSURLResponse *)resp completionHandler:(void (^)(NSURLSessionResponseDisposition))reply {
    NSInteger code = [(NSHTTPURLResponse *)resp statusCode];
    if (code == 429) self.problem = @"Modrinth 请求过于频繁，请稍后重试。";
    else if (code < 200 || code >= 300) self.problem = [NSString stringWithFormat:@"Modrinth 返回 HTTP %ld。", (long)code];
    else if (resp.expectedContentLength > (int64_t)self.limit) self.problem = @"服务器响应过大。";
    reply(self.problem ? NSURLSessionResponseCancel : NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveData:(NSData *)d {
    if (self.problem) return;
    if (d.length > self.limit - self.bytes.length) { self.problem = @"服务器响应过大。"; [t cancel]; }
    else [self.bytes appendData:d];
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t didCompleteWithError:(NSError *)err {
    NSString *msg = self.problem ?: err.localizedDescription; if (self.done) self.done(msg ? nil : self.bytes,msg);
    self.done = nil; [s finishTasksAndInvalidate]; self.session = nil;
}
@end

@interface NCLRResourceBrowser : UITableViewController <UISearchBarDelegate>
@property(nonatomic,copy) NSString *installDirectory;
@property(nonatomic,copy) void (^installed)(void);
@property(nonatomic,copy) NSDictionary *project, *version;
@property(nonatomic,copy) NSArray *rows;
@property(nonatomic,copy) NSString *query, *status;
@property(nonatomic,strong) MRBrowserRequest *request, *pictureRequest;
@property(nonatomic,strong) UIImage *preview;
@property(nonatomic) NSInteger offset;
@property(nonatomic) NSUInteger generation;
@property(nonatomic) BOOL more, allVersions, busy, retry, installing;
@end
@implementation NCLRResourceBrowser
- (void)viewDidLoad {
    [super viewDidLoad]; self.tableView.rowHeight = UITableViewAutomaticDimension; self.tableView.estimatedRowHeight = 76;
    self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
    if (self.navigationController.viewControllers.firstObject == self && self.navigationController.presentingViewController) self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemClose target:self action:@selector(mrClose)];
    if (self.version) {
        self.title = @"选择 ZIP 文件"; NSMutableArray *a = [NSMutableArray array];
        for (id f in MRArray(self.version[@"files"])) if (MRValidFile(MRDict(f))) [a addObject:f]; self.rows = a;
        self.status = a.count ? @"仅显示提供 SHA-512 且来自 Modrinth CDN 的 ZIP 文件。" : @"此版本没有带有效 SHA-512 的 Modrinth CDN ZIP 文件。";
    } else if (self.project) {
        self.title = MRText(self.project[@"title"]); [self mrPreview]; [self mrLoad:NO];
    } else {
        self.title = @"Modrinth 资源包"; UISearchBar *bar = [UISearchBar new]; bar.delegate = self; bar.placeholder = @"搜索资源包名称或关键词"; bar.showsCancelButton = YES; [bar sizeToFit]; self.tableView.tableHeaderView = bar; self.query = @""; [self mrLoad:NO];
    }
}
- (void)mrClose { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)dealloc { [_request cancel]; [_pictureRequest cancel]; }
- (void)searchBarSearchButtonClicked:(UISearchBar *)bar { [bar resignFirstResponder]; self.query = [bar.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]; [self mrLoad:NO]; }
- (void)searchBarCancelButtonClicked:(UISearchBar *)bar { bar.text = @""; [self searchBarSearchButtonClicked:bar]; }
- (void)mrPreview {
    NSURL *url = nil; for (id p in MRArray(self.project[@"gallery"])) if ((url = MRCDN(p))) break;
    if (!url) url = MRCDN(self.project[@"icon_url"]); if (!url) return;
    __weak typeof(self) weak = self;
    self.pictureRequest = [MRBrowserRequest get:url limit:2*1024*1024 done:^(NSData *d, NSString *err) {
        if (!d) return; UIImage *img = [[UIImage imageWithData:d] imageByPreparingThumbnailOfSize:CGSizeMake(800,450)];
        dispatch_async(dispatch_get_main_queue(), ^{ weak.preview = img; [weak.tableView reloadData]; });
    }];
}
- (void)mrLoad:(BOOL)append {
    [self.request cancel]; NSUInteger token = ++self.generation;
    if (!append) { self.rows = @[]; self.offset = 0; self.more = NO; }
    BOOL detail = self.project != nil, all = self.allVersions; self.retry = NO; self.busy = YES; self.status = @"正在连接 Modrinth…"; [self.tableView reloadData];
    NSURL *url = detail ? MRAPI([NSString stringWithFormat:@"project/%@/version",self.project[@"project_id"]], all ? @{} : @{@"game_versions":@"[\"26.3\"]"}) : MRAPI(@"search", @{@"query":self.query ?: @"", @"facets":@"[[\"project_type:resourcepack\"]]", @"index": self.query.length ? @"relevance" : @"downloads", @"offset":@(self.offset).stringValue, @"limit":@"20"});
    __weak typeof(self) weak = self;
    self.request = [MRBrowserRequest get:url limit:12*1024*1024 done:^(NSData *data, NSString *error) {
        id json = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        id records = detail ? json : MRDict(json)[@"hits"]; id total = MRDict(json)[@"total_hits"];
        NSString *problem = error ?: (([records isKindOfClass:NSArray.class] && (detail || [total isKindOfClass:NSNumber.class])) ? nil : @"Modrinth 返回了无法读取的数据。");
        NSMutableArray *valid = [NSMutableArray array]; NSArray *raw = MRArray(records);
        if (!problem) for (id obj in raw) {
            NSDictionary *r = MRDict(obj);
            if (detail) { if (MRText(r[@"id"]).length && (all || [MRArray(r[@"game_versions"]) containsObject:@"26.3"])) [valid addObject:r]; }
            else { NSString *pid = MRText(r[@"project_id"]); if (pid.length && [pid rangeOfCharacterFromSet:NSCharacterSet.alphanumericCharacterSet.invertedSet].location == NSNotFound && [r[@"project_type"] isEqual:@"resourcepack"]) [valid addObject:r]; }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            typeof(self) vc = weak; if (!vc || vc.generation != token) return;
            vc.busy = NO; vc.request = nil; vc.retry = problem != nil;
            if (problem) vc.status = [problem stringByAppendingString:@"\n点按重试"];
            else {
                vc.rows = [vc.rows arrayByAddingObjectsFromArray:valid]; vc.offset += raw.count;
                vc.more = !detail && raw.count && vc.offset < [total integerValue];
                vc.status = vc.more ? @"加载更多资源包" : (vc.rows.count ? @"已显示全部结果" : (detail && !all ? @"没有标注游戏版本 26.3 的发布。可切换到「全部版本」。" : @"没有找到结果。"));
            } [vc.tableView reloadData];
        });
    }];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView { return self.project && !self.version ? 2 : 1; }
- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)s { return self.project && !self.version && !s ? (self.preview ? 3 : 2) : self.rows.count + 1; }
- (NSString *)tableView:(UITableView *)tv titleForHeaderInSection:(NSInteger)s {
    if (self.version) return MRText(self.version[@"name"]);
    return self.project ? (s ? @"选择发布版本" : @"项目预览 · Modrinth") : (self.query.length ? @"搜索结果" : @"热门资源包");
}
- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip {
    UITableViewCell *cell = [tv dequeueReusableCellWithIdentifier:@"MRRow"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"MRRow"];
    UIListContentConfiguration *c = [UIListContentConfiguration subtitleCellConfiguration];
    c.textProperties.numberOfLines = 0; c.secondaryTextProperties.numberOfLines = 0;
    cell.accessoryView = nil; cell.accessoryType = UITableViewCellAccessoryNone; cell.selectionStyle = UITableViewCellSelectionStyleNone;
    if (self.project && !self.version && ip.section == 0) {
        if (ip.row == 0) {
            c.text = self.title; c.secondaryText = [NSString stringWithFormat:@"%@\n\n作者：%@\n许可：%@\n下载：%@\n分类：%@\n\n版本标签由发布者提供；未验证与 Horizon 的兼容性。",MRText(self.project[@"description"]),MRText(self.project[@"author"]),MRText(self.project[@"license"]),self.project[@"downloads"] ?: @"—",MRList(self.project[@"display_categories"])];
        } else if (ip.row == 1) {
            c.text = @"全部版本"; c.secondaryText = self.allVersions ? @"显示所有发布" : @"仅显示标注 26.3 的发布"; UISwitch *sw = [UISwitch new]; sw.on = self.allVersions; sw.accessibilityLabel = @"显示全部版本"; [sw addTarget:self action:@selector(mrToggle:) forControlEvents:UIControlEventValueChanged]; cell.accessoryView = sw;
        } else { c.image = self.preview; c.imageProperties.maximumSize = CGSizeMake(250,145); cell.accessibilityLabel = @"项目预览图"; }
    } else if (ip.row == (NSInteger)self.rows.count) {
        c.text = self.installing ? @"正在下载并校验 ZIP…" : self.status;
        if (!self.busy && !self.installing && (self.retry || self.more)) { c.textProperties.color = tv.tintColor; cell.selectionStyle = UITableViewCellSelectionStyleDefault; }
    } else {
        NSDictionary *r = self.rows[ip.row]; cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator; cell.selectionStyle = UITableViewCellSelectionStyleDefault;
        if (self.version) { c.text = MRText(r[@"filename"]); c.secondaryText = [NSString stringWithFormat:@"%@ · SHA-512%@", [r[@"size"] isKindOfClass:NSNumber.class] ? [NSByteCountFormatter stringFromByteCount:[r[@"size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile] : @"大小未知",[r[@"primary"] isEqual:@YES] ? @" · 主文件" : @""]; }
        else if (self.project) { c.text = MRText(r[@"name"]); c.secondaryText = [NSString stringWithFormat:@"%@ · %@\n游戏版本：%@",MRText(r[@"version_number"]),MRText(r[@"version_type"]),MRList(r[@"game_versions"])]; c.secondaryTextProperties.numberOfLines = 4; }
        else { c.text = MRText(r[@"title"]); c.secondaryText = [NSString stringWithFormat:@"%@ · %@ 次下载\n%@",MRText(r[@"author"]),r[@"downloads"] ?: @"—",MRText(r[@"description"])]; c.secondaryTextProperties.numberOfLines = 3; }
    }
    cell.contentConfiguration = c; return cell;
}
- (void)mrToggle:(UISwitch *)sw { self.allVersions = sw.on; [self mrLoad:NO]; }
- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)ip {
    [tv deselectRowAtIndexPath:ip animated:YES]; if (self.installing || (self.project && !self.version && !ip.section)) return;
    if (ip.row == (NSInteger)self.rows.count) { if (!self.busy && (self.retry || self.more)) [self mrLoad:self.offset > 0]; return; }
    NSDictionary *item = self.rows[ip.row]; if (self.version) { [self mrConfirm:item]; return; }
    [self.view endEditing:YES]; NCLRResourceBrowser *next = [[NCLRResourceBrowser alloc] initWithStyle:UITableViewStyleInsetGrouped]; next.installDirectory = self.installDirectory; next.installed = self.installed;
    next.project = self.project ?: item; if (self.project) next.version = item; [self.navigationController pushViewController:next animated:YES];
}
- (void)mrConfirm:(NSDictionary *)file {
    NSString *message = [NSString stringWithFormat:@"%@\n\n游戏版本标签不代表与 Horizon 兼容，部分材质、模型或依赖可能无法加载。安装只保存文件，不会自动启用。", MRText(file[@"filename"])];
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"兼容性未经验证，仍要安装？" message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"安装 ZIP" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        if (self.installing) return;
        self.installing = YES; [self.tableView reloadData];
        void (^finish)(NSString *) = ^(NSString *err) {
            self.installing = NO; [self.tableView reloadData]; if (!err && self.installed) self.installed();
            if (!self.view.window || self.navigationController.topViewController != self) return;
            UIAlertController *done = [UIAlertController alertControllerWithTitle:err ? @"安装失败" : @"已保存资源包" message:err ?: @"在游戏内打开「设置 → 资源包」，选中此资源包并启用。若显示异常，请停用该包。" preferredStyle:UIAlertControllerStyleAlert];
            [done addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:nil]]; [self presentViewController:done animated:YES completion:nil];
        };
        if (!self.installDirectory.isAbsolutePath || !MRValidFile(file)) finish(@"安装目录或下载文件无效。");
        else NCLRInstallResourcePack(file, self.installDirectory, finish);
    }]]; [self presentViewController:a animated:YES completion:nil];
}
@end
