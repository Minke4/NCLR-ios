@interface NCLRDownloadCenter : UITableViewController
@end
@implementation NCLRDownloadCenter
- (void)viewDidLoad { [super viewDidLoad]; self.title=@"在线下载中心"; self.tableView.rowHeight=UITableViewAutomaticDimension; self.tableView.estimatedRowHeight=78;
 self.navigationItem.leftBarButtonItem=[[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(closeCenter)]; }
- (void)closeCenter { [self dismissViewControllerAnimated:YES completion:nil]; }
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s { return 4; }
- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s { return @"资源包安装后在游戏设置中启用。其余三类仅下载文件，不替换当前游戏，也不会执行模组或安装整合包依赖。"; }
- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)p {
 UITableViewCell *c=[t dequeueReusableCellWithIdentifier:@"catalog"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"catalog"];
 c.textLabel.text=@[@"游戏全版本",@"模组",@"整合包",@"资源包"][p.row]; c.detailTextLabel.text=@[@"Mojang 官方目录 · 登录后可保存可用的客户端 JAR",@"Modrinth · 搜索并保存 Java 模组 JAR",@"Modrinth · 搜索并保存 .mrpack 清单包",@"Modrinth · 安装材质 ZIP，在游戏中启用"][p.row]; c.detailTextLabel.numberOfLines=0; c.accessoryType=UITableViewCellAccessoryDisclosureIndicator;return c;
}
- (void)tableView:(UITableView *)t didSelectRowAtIndexPath:(NSIndexPath *)p {
 [t deselectRowAtIndexPath:p animated:YES]; UITableViewController *page=nil;
 if(p.row==0) page=[[NCLRAllVersions alloc] initWithStyle:UITableViewStyleInsetGrouped];
 else if(p.row==1 || p.row==2) {NCLRArchiveBrowser *b=[[NCLRArchiveBrowser alloc] initWithStyle:UITableViewStyleInsetGrouped]; b.modpacks=p.row==2; page=b;}
 else {NCLRResourceBrowser *b=[[NCLRResourceBrowser alloc] initWithStyle:UITableViewStyleInsetGrouped]; b.installDirectory=[NCLRDocuments() stringByAppendingPathComponent:@"resourcepacks"]; page=b;}
 [self.navigationController pushViewController:page animated:YES];
}
@end
static void NCLRShowDownloadCenter(UIViewController *presenter) { NCLRDownloadCenter *home=[[NCLRDownloadCenter alloc] initWithStyle:UITableViewStyleInsetGrouped]; UINavigationController *nav=[[UINavigationController alloc] initWithRootViewController:home]; nav.modalPresentationStyle=UIModalPresentationFullScreen; [presenter presentViewController:nav animated:YES completion:nil]; }
