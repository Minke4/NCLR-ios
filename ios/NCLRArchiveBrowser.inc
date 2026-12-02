// Included at file scope after NCLRResourceBrowser.inc.
static void NCLRCatalogSave(NSDictionary *file, NSString *kind, void (^completion)(NSString *error));

static BOOL NCLRArchiveID(id value) {
    static NSCharacterSet *invalid; static dispatch_once_t once;
    dispatch_once(&once, ^{ invalid = [NSCharacterSet characterSetWithCharactersInString:@"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"].invertedSet; });
    NSString *s = MRText(value);
    return s.length && s.length <= 64 && [s rangeOfCharacterFromSet:invalid].location == NSNotFound;
}
static BOOL NCLRArchiveFile(NSDictionary *file, BOOL packs) {
    NSString *name = MRText(file[@"filename"]), *hash = MRText(MRDict(file[@"hashes"])[@"sha512"]);
    NSCharacterSet *bad = [NSCharacterSet characterSetWithCharactersInString:@"0123456789ABCDEFabcdef"].invertedSet;
    return [name.pathExtension.lowercaseString isEqualToString:packs ? @"mrpack" : @"jar"] &&
        [name isEqual:name.lastPathComponent] && ![name hasPrefix:@"."] && ![name containsString:@"\\"] &&
        [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location == NSNotFound && MRCDN(file[@"url"]) &&
        [file[@"size"] isKindOfClass:NSNumber.class] && [file[@"size"] longLongValue] > 0 &&
        hash.length == 128 && [hash rangeOfCharacterFromSet:bad].location == NSNotFound;
}

@interface NCLRArchiveBrowser : UITableViewController <UISearchBarDelegate>
@property(nonatomic) BOOL modpacks;
@property(nonatomic,copy) NSDictionary *project, *version;
@property(nonatomic,copy) NSArray *rows, *versionIDs;
@property(nonatomic,copy) NSString *query, *status;
@property(nonatomic,strong) MRBrowserRequest *request;
@property(nonatomic) NSUInteger offset, generation;
@property(nonatomic) BOOL loading, retry, more, saving;
@end

@implementation NCLRArchiveBrowser
- (NSString *)categoryName { return self.modpacks ? @"整合包" : @"模组"; }
- (NSString *)projectType { return self.modpacks ? @"modpack" : @"mod"; }
- (void)viewDidLoad {
    [super viewDidLoad]; self.rows = @[];
    self.tableView.rowHeight = UITableViewAutomaticDimension; self.tableView.estimatedRowHeight = 90;
    self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
    if (self.navigationController.viewControllers.firstObject == self || self.navigationController.presentingViewController)
        self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemClose target:self action:@selector(closeBrowser)];
    if (self.version) {
        self.title = @"选择下载文件"; NSMutableArray *files = [NSMutableArray array];
        for (id f in MRArray(self.version[@"files"])) if (NCLRArchiveFile(MRDict(f),self.modpacks)) [files addObject:f];
        self.rows = files;
        self.status = files.count ? @"点按文件以保存原件。不会安装、解压或运行。" : [NSString stringWithFormat:@"此版本没有可校验的 .%@ 文件。",self.modpacks ? @"mrpack" : @"jar"];
    } else {
        if (self.project) self.title = MRText(self.project[@"title"]);
        else {
            self.title = [@"Modrinth " stringByAppendingString:self.categoryName];
            UISearchBar *bar = [UISearchBar new]; bar.delegate = self; bar.showsCancelButton = YES;
            bar.placeholder = [NSString stringWithFormat:@"搜索%@名称或关键词",self.categoryName]; [bar sizeToFit]; self.tableView.tableHeaderView = bar;
        }
        [self loadPage];
    }
}
- (void)closeBrowser { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)dealloc { [_request cancel]; }
- (void)searchBarSearchButtonClicked:(UISearchBar *)bar {
    [bar resignFirstResponder]; self.query = [bar.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    self.rows = @[]; self.offset = 0; self.more = NO; [self loadPage];
}
- (void)searchBarCancelButtonClicked:(UISearchBar *)bar { bar.text = @""; [self searchBarSearchButtonClicked:bar]; }
- (void)loadPage {
    [self.request cancel]; NSUInteger token = ++self.generation, offset = self.offset;
    self.loading = YES; self.retry = NO; self.status = @"正在读取 Modrinth…"; [self.tableView reloadData];
    NSString *pid = MRText(self.project[@"project_id"]), *type = self.projectType;
    BOOL index = self.project && !self.versionIDs, search = !self.project;
    NSURL *url; NSUInteger step = 20; NSArray *batch = nil;
    if (search) url = MRAPI(@"search", @{@"facets":[NSString stringWithFormat:@"[[\"project_type:%@\"]]", type], @"query":self.query ?: @"", @"offset":@(offset).stringValue, @"limit":@(step).stringValue, @"index":self.query.length ? @"relevance" : @"downloads"});
    else if (index) url = MRAPI([@"project/" stringByAppendingString:pid], @{});
    else {
        step = MIN(step,self.versionIDs.count-offset); batch = [self.versionIDs subarrayWithRange:NSMakeRange(offset,step)];
        NSData *ids = [NSJSONSerialization dataWithJSONObject:batch options:0 error:NULL];
        url = MRAPI(@"versions", @{@"ids":[[NSString alloc] initWithData:ids encoding:NSUTF8StringEncoding]});
    }
    __weak typeof(self) weak = self;
    self.request = [MRBrowserRequest get:url limit:8*1024*1024 done:^(NSData *data, NSString *error) {
        id json = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
        NSDictionary *dict = MRDict(json); id list = search ? dict[@"hits"] : index ? dict[@"versions"] : json;
        NSString *problem = error;
        if (!problem && (![list isKindOfClass:NSArray.class] || (search && ![dict[@"total_hits"] isKindOfClass:NSNumber.class]) || (index && (![dict[@"id"] isEqual:pid] || ![dict[@"project_type"] isEqual:type])))) problem = @"Modrinth 返回了无法读取的数据。";
        NSMutableArray *valid = [NSMutableArray array];
        if (!problem) for (id obj in list) {
            NSDictionary *r = MRDict(obj);
            if (index ? NCLRArchiveID(obj) : search ? (NCLRArchiveID(r[@"project_id"]) && [r[@"project_type"] isEqual:type]) : ([r[@"project_id"] isEqual:pid] && [batch containsObject:r[@"id"] ?: @""])) [valid addObject:obj];
        }
        if (!problem && !index && !search) [valid sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) { return [MRText(b[@"date_published"]) compare:MRText(a[@"date_published"])]; }];
        dispatch_async(dispatch_get_main_queue(), ^{
            typeof(self) vc = weak; if (!vc || vc.generation != token) return;
            vc.loading = NO; vc.request = nil; vc.retry = problem != nil;
            if (problem) vc.status = [problem stringByAppendingString:@"\n点按重试"];
            else {
                if (index) {
                    vc.versionIDs = valid.reverseObjectEnumerator.allObjects;
                    if (vc.versionIDs.count) { [vc loadPage]; return; }
                } else {
                    vc.rows = [vc.rows arrayByAddingObjectsFromArray:valid]; vc.offset += search ? [list count] : step;
                    vc.more = search ? ([list count] > 0 && vc.offset < [dict[@"total_hits"] unsignedIntegerValue]) : vc.offset < vc.versionIDs.count;
                }
                vc.status = vc.more ? @"加载更多" : vc.rows.count ? @"已显示全部结果" : (search ? @"没有找到项目，试试其他关键词。" : @"此项目暂无公开版本。");
            }
            [vc.tableView reloadData];
        });
    }];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)tv { return self.project ? 2 : 1; }
- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)section { return self.project && !section ? 1 : self.rows.count + 1; }
- (NSString *)tableView:(UITableView *)tv titleForHeaderInSection:(NSInteger)section {
    if (self.project) return section ? (self.version ? @"可保存的文件" : @"选择发布版本") : @"项目信息";
    return self.query.length ? @"搜索结果" : [@"热门" stringByAppendingString:self.categoryName];
}
- (NSString *)compatibility:(NSDictionary *)v {
    NSString *loaders = MRList(v[@"loaders"]), *games = MRList(v[@"game_versions"]);
    return [NSString stringWithFormat:@"加载器：%@\n游戏版本：%@",loaders.length ? loaders : @"未标注",games.length ? games : @"未标注"];
}
- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip {
    UITableViewCell *cell = [tv dequeueReusableCellWithIdentifier:@"archive"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"archive"];
    UIListContentConfiguration *c = [UIListContentConfiguration subtitleCellConfiguration]; c.textProperties.numberOfLines = 0; c.secondaryTextProperties.numberOfLines = 0;
    BOOL action = NO; cell.accessoryType = UITableViewCellAccessoryNone;
    if (self.project && !ip.section) {
        c.text = MRText(self.project[@"title"]); c.secondaryText = [NSString stringWithFormat:@"项目作者：%@\n%@\n\n%@",MRText(self.project[@"author"]),self.version ? [self compatibility:self.version] : MRText(self.project[@"description"]),self.version ? MRText(self.version[@"name"]) : @"兼容性由发布者标注；保存文件不会启用内容。"];
    } else if (ip.row == (NSInteger)self.rows.count) {
        c.text = self.saving ? @"正在下载并校验文件…" : self.status; action = !self.loading && !self.saving && (self.retry || self.more); if (action) c.textProperties.color = tv.tintColor;
    } else {
        NSDictionary *r = self.rows[ip.row]; action = !self.saving;
        if (self.version) {
            c.text = MRText(r[@"filename"]); c.secondaryText = [NSString stringWithFormat:@"%@ · SHA-512%@",[NSByteCountFormatter stringFromByteCount:[r[@"size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile], [r[@"primary"] isEqual:@YES] ? @" · 主文件" : @""];
            c.image = [UIImage systemImageNamed:@"arrow.down.circle"];
        } else {
            cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
            if (self.project) { c.text = MRText(r[@"name"]); c.secondaryText = [NSString stringWithFormat:@"%@ · %@\n%@",MRText(r[@"version_number"]),MRText(r[@"version_type"]),[self compatibility:r]]; }
            else { c.text = MRText(r[@"title"]); c.secondaryText = [NSString stringWithFormat:@"作者：%@ · %@ 次下载\n%@",MRText(r[@"author"]),r[@"downloads"] ?: @"—",MRText(r[@"description"])]; c.secondaryTextProperties.numberOfLines = 3; }
        }
    }
    cell.contentConfiguration = c; cell.selectionStyle = action ? UITableViewCellSelectionStyleDefault : UITableViewCellSelectionStyleNone; return cell;
}
- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)ip {
    [tv deselectRowAtIndexPath:ip animated:YES]; if (self.saving || (self.project && !ip.section)) return;
    if (ip.row == (NSInteger)self.rows.count) { if (!self.loading && (self.retry || self.more)) [self loadPage]; return; }
    NSDictionary *item = self.rows[ip.row];
    if (self.version) {
        NSString *kind = self.modpacks ? @"modpacks" : @"mods";
        UIAlertController *a = [UIAlertController alertControllerWithTitle:@"保存下载文件？" message:[NSString stringWithFormat:@"%@\n\n只保存原始文件，不安装、不解压，也不运行。",MRText(item[@"filename"])] preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
        [a addAction:[UIAlertAction actionWithTitle:@"下载并保存" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
            self.saving = YES; [self.tableView reloadData]; __weak typeof(self) weak = self;
            NCLRCatalogSave(item,kind,^(NSString *error) { dispatch_async(dispatch_get_main_queue(), ^{
                typeof(self) vc = weak; if (!vc) return; vc.saving = NO;
                vc.status = error ? [NSString stringWithFormat:@"保存失败：%@\n点按文件可重试。",error] : [NSString stringWithFormat:@"已保存：%@",MRText(item[@"filename"])]; [vc.tableView reloadData];
                if (vc.viewIfLoaded.window && vc.navigationController.topViewController == vc) UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,vc.status);
            }); });
        }]]; [self presentViewController:a animated:YES completion:nil]; return;
    }
    [self.view endEditing:YES]; NCLRArchiveBrowser *next = [[NCLRArchiveBrowser alloc] initWithStyle:UITableViewStyleInsetGrouped];
    next.modpacks = self.modpacks; next.project = self.project ?: item; if (self.project) next.version = item;
    [self.navigationController pushViewController:next animated:YES];
}
@end
