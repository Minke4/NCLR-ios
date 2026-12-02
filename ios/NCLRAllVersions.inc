// Include after MRBrowserRequest and NCLRCatalogSave in main_l1.m.
static NSString *NCLRSHA1Hex(NSData *data);
static BOOL AVMCAccountReady(void) {
    NCLRAuth *a = NCLRAuth.shared;
    return a.token.length && !NCLRTokenExpired(a.token) && !a.offlineProfile && a.uuid.length && NCLRAvatarURLForName(a.name);
}
static NSString *AVMCHash(id value) {
    NSString *s = MRText(value).lowercaseString;
    return s.length == 40 && [s rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet]].location == NSNotFound ? s : nil;
}
// Pinned exact HTTPS authorities. MRBrowserRequest rejects redirects; the save helper must too.
static NSURL *AVMCURL(id raw, BOOL jar, NSString *hash) {
    if (!hash || !MRText(raw).length) return nil;
    NSURLComponents *c = [NSURLComponents componentsWithString:raw];
    NSSet *hosts = jar ? [NSSet setWithObjects:@"piston-data.mojang.com", @"launcher.mojang.com", nil] : [NSSet setWithObject:@"piston-meta.mojang.com"];
    if (![c.scheme.lowercaseString isEqual:@"https"] || !c.host || ![hosts containsObject:c.host.lowercaseString] || c.user || c.password || c.port || c.query || c.fragment) return nil;
    if (![MRText(raw).lowercaseString hasPrefix:[NSString stringWithFormat:@"https://%@/", c.host.lowercaseString]]) return nil;
    if (jar) return [c.percentEncodedPath isEqual:[NSString stringWithFormat:@"/v1/objects/%@/client.jar",hash]] ? c.URL : nil;
    NSArray *p = [c.path componentsSeparatedByString:@"/"];
    return p.count == 5 && [p[1] isEqual:@"v1"] && [p[2] isEqual:@"packages"] && [p[3] isEqual:hash] && [p[4] hasSuffix:@".json"] ? c.URL : nil;
}

@interface NCLRAllVersions : UITableViewController <UISearchBarDelegate>
@property(nonatomic,copy) NSArray *versions, *filtered;
@property(nonatomic,strong) UISearchBar *search;
@property(nonatomic,strong) MRBrowserRequest *request;
@property(nonatomic) BOOL busy;
@end
@implementation NCLRAllVersions
- (void)viewDidLoad {
    [super viewDidLoad]; self.title = @"Minecraft Java 全版本";
    self.search = [[UISearchBar alloc] initWithFrame:CGRectMake(0,0,320,52)]; self.search.delegate = self;
    self.search.placeholder = @"搜索版本号、类型或发布日期"; self.tableView.tableHeaderView = self.search;
    self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemRefresh target:self action:@selector(reloadManifest)];
    [self reloadManifest];
}
- (void)dealloc { [_request cancel]; }
- (void)setWorking:(BOOL)working note:(NSString *)note {
    self.busy = working; self.navigationItem.rightBarButtonItem.enabled = !working; self.navigationItem.prompt = note;
}
- (void)notice:(NSString *)note {
    [self setWorking:NO note:@"仅保存官方客户端，不会启动游戏"];
    if (!self.view.window) return;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"官方版本目录" message:note preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:nil]]; [self presentViewController:a animated:YES completion:nil];
}
- (void)filterRows {
    NSString *q = [self.search.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    self.filtered = q.length ? [self.versions filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSDictionary *v, NSDictionary *bindings) {
        for (NSString *k in @[@"id",@"type",@"releaseTime"]) if ([MRText(v[k]) localizedCaseInsensitiveContainsString:q]) return YES;
        return NO;
    }]] : self.versions;
    [self.tableView reloadData];
}
- (void)searchBar:(UISearchBar *)bar textDidChange:(NSString *)s { [self filterRows]; }
- (void)searchBarSearchButtonClicked:(UISearchBar *)bar { [bar resignFirstResponder]; }
- (void)reloadManifest {
    if (self.busy) return;
    [self setWorking:YES note:@"正在读取 Mojang 官方清单…"];
    __weak typeof(self) weak = self;
    self.request = [MRBrowserRequest get:[NSURL URLWithString:@"https://piston-meta.mojang.com/mc/game/version_manifest_v2.json"] limit:8*1024*1024 done:^(NSData *data, NSString *err) {
        NSArray *rows = data ? MRArray(MRDict([NSJSONSerialization JSONObjectWithData:data options:0 error:NULL])[@"versions"]) : nil;
        BOOL valid = rows.count > 0;
        for (id v in rows) if (!MRText(MRDict(v)[@"id"]).length) { valid = NO; break; }
        dispatch_async(dispatch_get_main_queue(), ^{
            typeof(self) vc = weak; vc.request = nil;
            if (!valid) { [vc setWorking:NO note:@"Mojang 清单不可用，点刷新重试"]; return; }
            vc.versions = rows; [vc setWorking:NO note:@"仅保存官方客户端，不会启动游戏"]; [vc filterRows];
        });
    }];
}
- (NSString *)tableView:(UITableView *)tv titleForHeaderInSection:(NSInteger)section { return [NSString stringWithFormat:@"版本 %lu / %lu", (unsigned long)self.filtered.count, (unsigned long)self.versions.count]; }
- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)section { return self.filtered.count; }
- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)path {
    UITableViewCell *cell = [tv dequeueReusableCellWithIdentifier:@"MojangVersion"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"MojangVersion"];
    NSDictionary *row = self.filtered[path.row]; cell.textLabel.text = row[@"id"];
    NSString *date = MRText(row[@"releaseTime"]); cell.detailTextLabel.text = [NSString stringWithFormat:@"%@ · %@", MRText(row[@"type"]), [date substringToIndex:MIN((NSUInteger)10,date.length)]];
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator; return cell;
}
- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)path {
    [tv deselectRowAtIndexPath:path animated:YES]; if (self.busy) return; [self.search resignFirstResponder];
    NSDictionary *row = self.filtered[path.row]; NSString *vid = row[@"id"], *sha = AVMCHash(row[@"sha1"]);
    NSURL *url = AVMCURL(row[@"url"], NO, sha);
    if (!url) { [self notice:@"该版本没有可信的官方元数据地址或 SHA-1。 "]; return; }
    [self setWorking:YES note:@"正在校验版本元数据…"]; __weak typeof(self) weak = self;
    self.request = [MRBrowserRequest get:url limit:8*1024*1024 done:^(NSData *data, NSString *err) {
        NSString *problem = nil; NSDictionary *file = nil;
        if (err || !data) problem = @"Mojang 版本元数据暂时不可用，请稍后重试。";
        else if (![NCLRSHA1Hex(data) isEqual:sha]) problem = @"版本元数据 SHA-1 不匹配，已停止。";
        else {
            NSDictionary *meta = MRDict([NSJSONSerialization JSONObjectWithData:data options:0 error:NULL]);
            NSDictionary *client = MRDict(MRDict(meta[@"downloads"])[@"client"]);
            NSString *digest = AVMCHash(client[@"sha1"]); NSURL *jar = AVMCURL(client[@"url"], YES, digest); NSNumber *size = client[@"size"];
            if (![meta[@"id"] isEqual:vid]) problem = @"官方版本信息与所选版本不符。";
            else if (!jar || ![size isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)size) == CFBooleanGetTypeID() || size.longLongValue <= 0 || size.doubleValue != (double)size.longLongValue) problem = @"该版本没有可验证且受支持的官方客户端 JAR。";
            else {
                NSCharacterSet *unsafe = [[NSCharacterSet characterSetWithCharactersInString:@"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._"] invertedSet];
                NSString *label = vid.length <= 100 ? [[vid componentsSeparatedByCharactersInSet:unsafe] componentsJoinedByString:@"_"] : digest;
                file = @{@"filename":[NSString stringWithFormat:@"minecraft-%@.jar",label], @"url":jar.absoluteString, @"size":size, @"hashes":@{@"sha1":digest}};
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            typeof(self) vc = weak; vc.request = nil;
            if (problem) { [vc notice:problem]; return; }
            [vc setWorking:NO note:@"已校验版本元数据"];
            if (vc.view.window) [vc confirmFile:file version:vid];
        });
    }];
}
- (void)confirmFile:(NSDictionary *)file version:(NSString *)vid {
    NSString *size = [NSByteCountFormatter stringFromByteCount:[file[@"size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile];
    UIAlertController *a = [UIAlertController alertControllerWithTitle:vid message:[NSString stringWithFormat:@"官方客户端 JAR · %@\n仅保存到独立版本目录；不安装、不切换当前配置，也不会启动游戏。",size] preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"保存客户端 JAR" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        if (!AVMCAccountReady()) { [self notice:@"请先在账号页登录 Microsoft 正版 Minecraft 账号，再回来下载。 "]; return; }
        [self setWorking:YES note:@"正在下载并校验客户端 JAR…"]; __weak typeof(self) weak = self;
        NCLRCatalogSave(file, @"versions", ^(NSString *error) { dispatch_async(dispatch_get_main_queue(), ^{ [weak notice:error ?: @"官方客户端已保存到独立版本目录，未启动游戏。"]; }); });
    }]]; [self presentViewController:a animated:YES completion:nil];
}
@end
