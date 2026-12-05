# v1.1.0 变更清单

上游基线为 `71f618188ee5a40306b055946d617faf19b82ec2`。原生 Win32、C++20、静态 libsodium 和 v1 归档编码继续使用。窗口标题、菜单和文件属性的应用版本更新为 v1.1.0。

| 文件 | 状态 | 变更 |
| --- | --- | --- |
| `.github/workflows/build-release.yml`、`build.ps1` | 修改 | 编译新模块、链接 Windows API、提供仅编译测试的入口。Windows CI 增加 ARM64 原生测试及双向存档交换。 |
| `.gitignore`、`README.md` | 修改 | 忽略本地配置及暂存文件，更新操作、构建和恢复说明。 |
| `CHANGES.md`、`SECURITY.md`、`TESTING.md` | 新增 | 文件清单、威胁模型与内存审查、验收及验证结果。 |
| `resources/app.manifest`、`resources/app.rc`、`resources/resource.h` | 修改 | PerMonitorV2、Common Controls 6、版本资源及可本地化的对话框控件。 |
| `src/main.cpp`、`src/gui/main_window.cpp` | 修改 | 应用初始化错误、统一打开、键盘快捷键、系统及空闲锁定、状态和会话清理、手动备份、DPI 和窗口位置。 |
| `src/gui/dialogs.cpp`、`src/gui/dialogs.hpp` | 修改 | 文件夹拖放、三选一草稿对话框、密码及输入控件清理、双语提示。 |
| `src/gui/open_flow.hpp`、`src/gui/strings.cpp`、`src/gui/strings.hpp` | 新增 | 可测试的切换顺序和集中双语字符串表。 |
| `src/journal/journal.cpp`、`src/journal/journal.hpp` | 修改 | 归档预检查、级联提交结果、合法前缀核对、只读恢复和一致加密备份。阅读私钥的访问保护。 |
| `src/journal/checkpoint.cpp`、`src/journal/checkpoint.hpp` | 新增 | DPAPI 用户范围检查点、路径身份、边界比较和实例间串行化。 |
| `src/journal/block.cpp`、`src/journal/block.hpp`、`src/crypto/key_store.cpp` | 修改 | 历史时间缓冲擦除，区分认证错误和不支持的磁盘版本或算法。 |
| `src/util/file.cpp`、`src/util/file.hpp`、`src/util/types.hpp` | 修改 | 扩展长度路径、文件夹解析、原子更新和文件错误分类。 |
| `src/util/config.cpp`、`src/util/config.hpp` | 新增 | 便携 INI、设置默认值及 LocalAppData 回退。 |
| `src/util/secure_buffer.hpp` | 修改 | 检查显式锁页结果，增加栈缓冲 RAII 清理。 |
| `tests/journal_tests.cpp`、`tests/main.cpp`、`tests/test.hpp` | 修改 | 测试使用隔离的检查点目录，并保留既有测试入口。 |
| `tests/v11_tests.cpp`、`tests/v1_fixture.hpp` | 新增 | v1.1.0 回归和从原始 v1 代码生成的合成存档夹具。 |

独立检查点凭证导出和验证留待后续版本。当前版本优先覆盖本地历史保护和原始 v1 存档的读写兼容性。
