// Included inside NCLRSettingsController. Settings are read by NCLRDualSense.m.
- (void)installDualSenseSettings {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    [d registerDefaults:@{@"NCLRGyroAim": @NO, @"NCLRGyroSensitivity": @1.0, @"NCLRRumbleStrength": @1.0}];
    [self.stack addArrangedSubview:[self eyebrow:@"PS5 DualSense 手柄"]];
    UISwitch *aim = [UISwitch new];
    aim.on = [d boolForKey:@"NCLRGyroAim"];
    aim.accessibilityLabel = @"手柄体感瞄准";
    [aim addTarget:self action:@selector(dsAim:) forControlEvents:UIControlEventValueChanged];
    UIStackView *row = [[UIStackView alloc] initWithArrangedSubviews:@[[self eyebrow:@"手柄体感瞄准"], aim]];
    row.alignment = UIStackViewAlignmentCenter;
    [self.stack addArrangedSubview:row];
    for (NSString *key in @[@"NCLRRumbleStrength", @"NCLRGyroSensitivity"]) {
        BOOL rumble = [key isEqual:@"NCLRRumbleStrength"];
        UISlider *slider = [UISlider new];
        slider.minimumValue = rumble ? 0.f : 0.1f;
        slider.maximumValue = rumble ? 1.f : 3.f;
        slider.value = [d floatForKey:key];
        slider.accessibilityIdentifier = key;
        slider.accessibilityLabel = rumble ? @"手柄震动强度" : @"手柄陀螺仪灵敏度";
        UILabel *label = [self eyebrow:slider.accessibilityLabel];
        label.tag = 901;
        UIStackView *column = [[UIStackView alloc] initWithArrangedSubviews:@[label, slider]];
        column.axis = UILayoutConstraintAxisVertical;
        [self.stack addArrangedSubview:column];
        [self updateDSLabel:slider];
        [slider addTarget:self action:@selector(dsSlider:) forControlEvents:UIControlEventValueChanged];
    }
    [self.stack addArrangedSubview:[self button:@"检测手柄并测试震动" action:@selector(dsProbe) primary:NO]];
}
- (void)dsAim:(UISwitch *)sender {
    [NSUserDefaults.standardUserDefaults setBool:sender.on forKey:@"NCLRGyroAim"];
}
- (void)updateDSLabel:(UISlider *)s {
    BOOL rumble = [s.accessibilityIdentifier isEqual:@"NCLRRumbleStrength"];
    s.accessibilityValue = rumble ? [NSString stringWithFormat:@"%.0f%%", 100*s.value] : [NSString stringWithFormat:@"%.1f×", s.value];
    UILabel *label = (UILabel *)[s.superview viewWithTag:901];
    label.text = [NSString stringWithFormat:@"%@　%@", s.accessibilityLabel, s.accessibilityValue];
}
- (void)dsSlider:(UISlider *)s {
    [NSUserDefaults.standardUserDefaults setFloat:s.value forKey:s.accessibilityIdentifier];
    [self updateDSLabel:s];
}
- (void)dsProbe {
    nclr_dualsense_rumble(1.0f, 0.25f);
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"DualSense 能力检测" message:nclr_dualsense_status() preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}
