# GLv4 四边形兼容绘制回归

在已配置 Clang 和 C 运行库的 x64 主机上，从仓库根目录执行：

```powershell
pwsh -NoProfile -File tools/glv4/quads-test/run.ps1
```

测试直接包含生产头文件，模拟真实 GL 入口；不依赖设备、图形库或应用构建。四种平台宏组合应依次输出三次 `target-off PASS` 和一次 `target-on PASS`。正向组还会检查版本和渲染器开关、未写回的状态、当前 VAO 的 EBO 切换、双面填充、两种激发顶点、极限计数、索引内容及每次调用恰好提交一次。

宿主模拟不证明目标编译器宏、设备画面或性能。正式包另需确认 ARM64 OHOS 启动日志 `guard: GLv4 compatibility QUADS enabled for 1.16.5`，并检查标题及世界遮挡。用户可在额外渲染环境变量中设 `MEOW_GL_QUADS=0` 后重启游戏关闭。
