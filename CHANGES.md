# Sealed Journal 版本变更

## v2.0.0

v1.2.0 已引入第二代主要功能。本次将软件发行号调整为 v2.0.0，涵盖「关于」、Windows 版本资源和发布包。既有 v1/v2 存档格式与兼容规则沿用，v1.2.0 的标签和发行记录保留。

- 新建和迁移共用发布步骤。目录改名前先保存游标和临时路径预留。改名失败后可在目标路径空出时重试，已有正式可信绑定继续阻止替换。若目录已提交而本地绑定尚未完成，重新打开同一存档可继续核验并完成绑定。
- 加密备份在创建目标前拒绝以 `.journal-stage-` 开头的目录名（忽略大小写），并显示中英文提示。
- 新增发布失败、路径争用、检查点写入失败、保留目录名前缀和备份恢复的回归测试。重整双语用户说明及构建指南。CI 生成带版本号的 x64/ARM64 候选包和 SHA-256 清单，由维护者完成验收后发布。

## v1.2.0

基线 `23a61c1ba8ad48cabf7605ef3dcd1c0111b396c1`。按既有 v1.x 发布编号提升次版本，存档协议独立编号为 v2。[简体中文与英文 Release 更新日志](https://github.com/huzhonghe2011/sealed-journal/releases/tag/v1.2.0)

| 状态 | 文件 | 变更 |
| --- | --- | --- |
| 新增 | `src/journal/protocol.hpp`、`src/journal/v2.cpp`、`src/journal/v2.hpp` | 协议分发、v2 文件格式和角色隔离、Ed25519 签名、策略机、加密条目。 |
| 新增 | `src/journal/migration.cpp`、`src/journal/migration.hpp`、`src/journal/staging.cpp`、`src/journal/staging.hpp` | 升级路径注册、流式迁移及验收、独立检查点、暂存和原子发布。 |
| 新增 | `tests/v2_codec_tests.cpp`、`tests/v2_tests.cpp` | 安全向量、兼容、错误与故障路径、双架构 v2 夹具。 |
| 新增 | `docs/protocol-v1.md`、`docs/protocol-v2.md`、`docs/user-guide.md`、`docs/releases/v1.2.0.md` | 归档原 v1 规范，新增 v2、双语指南与发布说明。 |
| 修改 | `src/journal/block.cpp`、`src/journal/block.hpp`、`src/journal/journal.cpp`、`src/journal/journal.hpp`、`src/journal/checkpoint.cpp`、`src/journal/checkpoint.hpp` | 保留 v1 编码，使同一归档服务分发 v2 请求，增加标题、写入身份、检查点与候选策略恢复。 |
| 修改 | `src/crypto/crypto.cpp`、`src/util/types.hpp`、`src/util/file.cpp`、`src/util/config.cpp`、`src/util/config.hpp` | v2 的大小边界，明确写入错误，保存分栏比例。 |
| 修改 | `src/gui/main_window.cpp`、`src/gui/dialogs.cpp`、`src/gui/dialogs.hpp`、`src/gui/strings.cpp`、`src/gui/strings.hpp` | 可选标题、阅读分栏、双语安全菜单和带进度的迁移。 |
| 修改 | `resources/app.manifest`、`resources/app.rc`、`resources/resource.h`、`.gitignore` | 应用版本、控件资源与暂存文件忽略规则。 |
| 修改 | `build.ps1`、`.github/workflows/build-release.yml`、`tests/main.cpp`、`tests/test.hpp`、`tests/journal_tests.cpp`、`tests/v11_tests.cpp` | 保留 v1 测试，新增 v2 入口、原生 CI 两向互读和双语发行材料。 |
| 修改 | `README.md`、`SECURITY.md`、`TESTING.md`、`CHANGES.md` | 使用、构建、威胁边界、测试状态和文件清单。 |
| 删除 | 无 | — |

## v1.1.0 变更清单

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
