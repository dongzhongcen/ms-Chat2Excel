# Chat2ExcelEasy

[在线预览 Chat2ExcelEasy](https://chat2excel-easy-wr92.onrender.com/)

在浏览器上传 `.xlsx` 后即可提问。文件区只显示文件名，默认分析第一张有数据的工作表。C++ 服务通过 OpenAI 兼容的 Chat Completions 接口调用模型，再用 SSE 把 Markdown 回答逐段送回页面。

## 从源码运行

1. 准备 Linux 下的 C++17 工具链、CMake、Git、spdlog、libcurl 和 OpenSSL 开发包。Ubuntu 可安装 `build-essential cmake git ca-certificates libspdlog-dev libcurl4-openssl-dev libssl-dev`。工作区的 `libSource` 与 `ms-Chat2Excel` 同级，里面已有 OpenXLSX 和日志脚手架。首次配置会下载缺失的依赖。
2. 在 `ms-Chat2Excel` 根目录编译。

   ```bash
   cmake -S chat2ExcelEasy -B ../.build/chat2excel
   cmake --build ../.build/chat2excel -j 4
   ```

3. 启动 `../.build/chat2excel/chat2excel_server`，打开 [本地页面](http://127.0.0.1:8080/)。这时可试用首页示例，也可上传自己的工作簿。只构建解析库时可用 `-DCHAT2EXCEL_BUILD_SERVER=OFF`。
4. 服务默认连接基元律动。在启动服务的终端设置基元律动 API Key，并填写账号模型列表里的完整模型 ID。下面使用支持 Chat Completions 的 `deepseek-v4.1-flash-1214` 举例。[基元律动模型公告](https://tokenrhythm.studio/docs/updates)

   ```bash
   export CHAT2EXCEL_MODEL=deepseek-v4.1-flash-1214
   read -rsp '基元律动 API Key：' CHAT2EXCEL_API_KEY
   export CHAT2EXCEL_API_KEY
   printf '\n'
   ../.build/chat2excel/chat2excel_server
   ```

   `CHAT2EXCEL_MODEL_URL` 可覆盖默认的 `https://tokenrhythm.studio/v1/chat/completions`。使用过其他供应商的环境变量时，运行 `unset CHAT2EXCEL_MODEL_URL` 即可恢复默认地址。无鉴权的本地模型可省略密钥。

   `CHAT2EXCEL_HOST` 和 `CHAT2EXCEL_PORT` 默认分别为 `127.0.0.1` 和 `8080`。`/health` 用于判断服务是否启动、是否填写模型名。实际鉴权和模型可用性通过发出一条问题来确认。
5. 上传一份有多个工作表的 Excel，用第一张有数据的工作表上的已知答案验证问答。生成时可以点击 **停止**，也可以更换文件后继续提问。

## 实现顺序与原因

| 步骤 | 目前的项目怎么做 | 原因 |
| --- | --- | --- |
| 1. 解析 Excel | 复用 OpenXLSX，按工作表读取矩形数据，保留空单元格的位置及小数精度。原有 CSV 导出接口仍可供独立调用。 | 先验证行列和数值，问答才有可靠的数据来源。 |
| 2. 建 HTTP 入口 | cpp-httplib 提供首页、健康检查及 API，浏览器从同一个地址加载页面和发请求。 | 单进程即可联调，减少额外服务和跨域配置。 |
| 3. 上传 Excel | `POST /api/uploadFile` 校验文件并解析，返回随机文件 ID 和工作表列表。页面只显示文件名，自动选择第一张有数据的工作表。 | 上传成功即可提问，原始文件名无需作为服务器路径。 |
| 4. 组装模型输入 | `POST /api/sendMessage` 根据文件 ID、工作表和问题查出整张表。以 JSON 保留行列结构，用独立的系统消息声明分析要求。 | 分隔指令和表格数据有助于模型正确理解输入。超出上下文预算时提示拆表，避免静默截断影响计算。 |
| 5. 返回流式回答 | 服务端向浏览器转发 `delta`、`done` 或 `error` 事件。页面将 Markdown 渲染为标题、列表、表格和代码块；更换文件或停止回答时会取消相关请求。 | 用户边生成边阅读，服务端能区分完成、失败和断流，旧回答不会写入新文件的页面。 |
| 6. 处理生命周期 | 原始上传文件只在解析期间保存在临时目录。解析结果最多缓存 16 份，文件 ID 一小时后失效，服务重启后重新上传。 | 给本地演示设定明确的内存和存储边界，也让用户知道何时需要重新上传。 |

单次上传上限为 8 MiB，解压后 32 MiB。每份工作簿最多 32 张工作表、合计 10 万单元格和 512 KiB 单元格文本。单张表最多 10,000 行、128 列，问答输入中的表格 JSON 上限为 96 KiB。使用外部模型时，问题和选中工作表的数据会发送给该模型服务。该版本面向本机使用，每个问题独立提交。

模型接口参考 [Chat Completions API](https://developers.openai.com/api/reference/resources/chat/subresources/completions/methods/create)。

## 参考仓库的完整演进

以下按实际提交顺序概括了上游如何从单机验证扩展到七个服务。[完整提交记录](https://gitee.com/zhibite-edu/chat2data-tech/commits/master)

| 阶段 | 提交 | 为什么按这个顺序做 |
| --- | --- | --- |
| 1. 单机版跑通 | [`53cb2a0`](https://gitee.com/zhibite-edu/chat2data-tech/commit/53cb2a0d0b850a69893a82b1f4920ad12bf94279) | 把解析、上传、提示词、流式问答和网页放在同一服务里，先检验最短的业务链路。 |
| 2. 建公共通信和用户入口 | [`d8be5b3`](https://gitee.com/zhibite-edu/chat2data-tech/commit/d8be5b318f53b55d33be1175e52e8b914ad74e36)、[`c693e0f`](https://gitee.com/zhibite-edu/chat2data-tech/commit/c693e0fb8a6766a73d6335c946de59ffc36c6da9)、[`d806a20`](https://gitee.com/zhibite-edu/chat2data-tech/commit/d806a20fafbc76892a055d0f49186c877fc96867) | 网关集中处理浏览器入口和服务转发。用户服务管理身份与会话，通知服务处理验证码等通知。后续文件、连接和对话可以关联用户。 |
| 3. 拆分文件与解析 | [`1d2dc27`](https://gitee.com/zhibite-edu/chat2data-tech/commit/1d2dc27aa2a19cb4f465d87b049108db0c9dee1e)、[`81e1682`](https://gitee.com/zhibite-edu/chat2data-tech/commit/81e16824108b7f94b9e2c67ffc36dd6deb6a4e44)、[`50fb175`](https://gitee.com/zhibite-edu/chat2data-tech/commit/50fb1756684fcdab3f647cd603777ec4abc1ec3c) | 文件服务管理工作簿和元数据，解析服务专心读取表格。把上传接口接回网关后，浏览器能按统一入口操作。 |
| 4. 接入数据库并联调 | [`a800dc6`](https://gitee.com/zhibite-edu/chat2data-tech/commit/a800dc68e43b8641105860c19d19326266062efe)、[`548e5b7`](https://gitee.com/zhibite-edu/chat2data-tech/commit/548e5b791cf8c435f20d0a17590024d02d5e0fc3)、[`195ed30`](https://gitee.com/zhibite-edu/chat2data-tech/commit/195ed3024fc96acd548515be0e0cae63a33bb6fb)、[`76ab050`](https://gitee.com/zhibite-edu/chat2data-tech/commit/76ab05082bd0293f77a735d986a8d6b58f46def9) | 先明确数据库服务接口，再实现驱动和服务，联通网关、用户、Excel、文件、数据库。这样接入 AI 前可独立确认表格和数据库两条数据来源。 |
| 5. 接入 AI 与网关消息 | [`88d271b`](https://gitee.com/zhibite-edu/chat2data-tech/commit/88d271b052b3ed7c810c4d9040a765d40b9dd24d)、[`bd40406`](https://gitee.com/zhibite-edu/chat2data-tech/commit/bd40406a1f88e43d40b0649f7e6e6d302c59fb27)、[`727b24e`](https://gitee.com/zhibite-edu/chat2data-tech/commit/727b24e1136b76ed58a383e03defb912985c4046) | AI 服务管理对话并组织模型输入，网关把消息和回复接到浏览器。在数据来源和 RPC 已联通后加入这一层，更容易定位错误。 |
| 6. 修复全链路问题 | [`8812cd7`](https://gitee.com/zhibite-edu/chat2data-tech/commit/8812cd76cf64bedb025772a9a29cac9ff1bef698)、[`01f01d9`](https://gitee.com/zhibite-edu/chat2data-tech/commit/01f01d952291985090dec6a027073b328221b8eb)、[`f2d90b0`](https://gitee.com/zhibite-edu/chat2data-tech/commit/f2d90b08f707cd6609b78841784fa9b5856b5599) | 检查摘要、消息和前后端状态，修正只有跨服务请求时才会出现的问题。 |
| 7. 打包和编排 | [`7bedab5`](https://gitee.com/zhibite-edu/chat2data-tech/commit/7bedab582e37b5bae3ad54ccb5753b71c1894c1d)、[`e8e8bff`](https://gitee.com/zhibite-edu/chat2data-tech/commit/e8e8bffc839e7828946dbae0ff670c92c04ab448)、[`02f7a86`](https://gitee.com/zhibite-edu/chat2data-tech/commit/02f7a864d6bbba6558c5ce49107254a40880ae5d)、[`ac35b9c`](https://gitee.com/zhibite-edu/chat2data-tech/commit/ac35b9c38a6241722d91ed6db40a81ceb368bfb4) | 镜像封装运行环境，Compose 统一描述七个进程的启动参数与网络。最后通过实际编排继续修正配置和服务的问题。 |

## 本地文件与测试入口

根目录的 [`chat2ExcelEasy`](chat2ExcelEasy/) 是当前可运行的单机版，上面的启动命令使用这里的代码。[解析器测试说明](chat2ExcelEasy/docment/3.%20ExcelParserTest.md) 提供 CTest 命令及前端滚动验收步骤。

[`reference/chat2data-tech`](reference/chat2data-tech/) 保留上游提交 [`624ee46`](https://gitee.com/zhibite-edu/chat2data-tech/commit/624ee4623affeb5dc8c375afd1382f05e6628822) 的全部 424 个 Git 跟踪文件。纳入后逐个核对了 Git blob 哈希。快照含 46 个 Markdown 文件、上游构建及测试入口、示例、板书、许可证和已跟踪的预编译文件，整个目录约 685 MiB。

预编译的 `chat2Data/bin/AIService` 由 Git LFS 管理。从远端克隆后，可用 `git lfs pull` 取回该文件的完整内容。

- [单机版教学文档](reference/chat2data-tech/chat2ExcelEasy/docment/) 和 [原始解析器测试](reference/chat2data-tech/chat2ExcelEasy/test/excelParserTest/)。
- [微服务源码与构建文件](svc_chat2Data/)、[微服务开发说明](reference/chat2data-tech/chat2Data/prompt/) 和 [微服务测试](reference/chat2data-tech/chat2Data/test/)。`svc_chat2Data` 指向快照里的同一份源码。用户认证、数据库问答和服务编排都可以在这里对照。微服务测试依赖上游的服务和开发包。
- [配套示例](reference/chat2data-tech/example/) 和 [课程板书](reference/chat2data-tech/Chat2Data板书/)。
