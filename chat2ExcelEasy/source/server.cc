#include "execlParser.h"
#include "model.h"

#include <curl/curl.h>
#include <httplib.h>
#include <miniz.h>
#include <nlohmann/json.hpp>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace {
using nlohmann::json;
using Clock = std::chrono::steady_clock;
using Workbook = std::vector<ExcelParser::Worksheet>;
constexpr std::size_t maxUpload = 8 * 1024 * 1024;
constexpr std::size_t maxContext = 96 * 1024;

std::string env(const char* name, const std::string& fallback = {})
{
    const auto* value = std::getenv(name);
    return value && *value ? value : fallback;
}

std::string fileId()
{
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) {
        throw std::runtime_error("无法生成文件标识");
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string id;
    for (const auto byte : bytes) {
        id += digits[byte >> 4];
        id += digits[byte & 15];
    }
    return id;
}

class WorkbookCache {
public:
    std::string insert(Workbook workbook)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        prune();
        if (entries_.size() >= 16) {
            const auto oldest = std::min_element(entries_.begin(), entries_.end(),
                [](const auto& left, const auto& right) {
                    return left.second.created < right.second.created;
                });
            entries_.erase(oldest);
        }
        auto id = fileId();
        while (entries_.count(id) != 0) {
            id = fileId();
        }
        entries_.emplace(id, Entry{Clock::now(),
            std::make_shared<Workbook>(std::move(workbook))});
        return id;
    }

    std::shared_ptr<const Workbook> get(const std::string& id)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        prune();
        const auto entry = entries_.find(id);
        return entry == entries_.end() ? nullptr : entry->second.workbook;
    }

private:
    struct Entry {
        Clock::time_point created;
        std::shared_ptr<const Workbook> workbook;
    };

    void prune()
    {
        const auto expiry = Clock::now() - std::chrono::hours(1);
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->second.created <= expiry) {
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
};

void validateArchive(const std::string& bytes)
{
    mz_zip_archive archive{};
    if (!mz_zip_reader_init_mem(&archive, bytes.data(), bytes.size(), 0)) {
        throw std::invalid_argument("无法读取 .xlsx 文件");
    }
    std::unique_ptr<mz_zip_archive, decltype(&mz_zip_reader_end)> reader(
        &archive, mz_zip_reader_end);
    const auto entries = mz_zip_reader_get_num_files(&archive);
    if (entries == 0 || entries > 1024) {
        throw std::length_error("工作簿包含过多文件或没有内容");
    }
    std::uint64_t remaining = 32 * 1024 * 1024;
    for (mz_uint index = 0; index < entries; ++index) {
        mz_zip_archive_file_stat info{};
        if (!mz_zip_reader_file_stat(&archive, index, &info)) {
            throw std::invalid_argument("工作簿的压缩数据无效");
        }
        if (info.m_uncomp_size > remaining) {
            throw std::length_error("工作簿解压后超过 32 MiB");
        }
        remaining -= info.m_uncomp_size;
    }
}

Workbook parseUpload(const std::string& bytes)
{
    validateArchive(bytes);
    auto directory = (std::filesystem::temp_directory_path() / "chat2excel-XXXXXX").string();
    if (!mkdtemp(directory.data())) {
        throw std::system_error(errno, std::generic_category(), "mkdtemp");
    }
    struct TempDirectory {
        std::filesystem::path path;
        ~TempDirectory() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } temporary{directory};
    const auto path = temporary.path / "workbook.xlsx";
    std::ofstream output(path, std::ios::binary);
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    return ExcelParser::readWorkbook(path.string());
}

void sendJson(httplib::Response& response, int status, const json& value)
{
    response.status = status;
    response.set_header("Cache-Control", "no-store");
    response.set_content(value.dump(), "application/json; charset=utf-8");
}

void sendError(httplib::Response& response, int status, const std::string& message)
{
    sendJson(response, status, {{"error", message}});
}

bool isXlsxName(std::string name)
{
    if (name.size() < 6 || name.size() > 255 || name.find('\0') != std::string::npos ||
        name.find_first_of("/\\") != std::string::npos) {
        return false;
    }
    std::transform(name.end() - 5, name.end(), name.end() - 5, [](unsigned char character) {
        return character >= 'A' && character <= 'Z' ? character + 'a' - 'A' : character;
    });
    return name.compare(name.size() - 5, 5, ".xlsx") == 0;
}

void upload(const httplib::Request& request, httplib::Response& response,
            WorkbookCache& cache)
{
    if (request.get_header_value("Content-Type") != "application/octet-stream") {
        return sendError(response, 415, "请上传 .xlsx 文件");
    }
    if (!isXlsxName(request.get_param_value("fileName")) || request.body.empty()) {
        return sendError(response, 400, "请选择非空 .xlsx 文件");
    }
    if (request.body.size() > maxUpload) {
        return sendError(response, 413, "文件不能超过 8 MiB");
    }
    try {
        auto workbook = parseUpload(request.body);
        if (workbook.empty()) {
            return sendError(response, 422, "工作簿没有可用工作表");
        }
        auto sheets = json::array();
        for (const auto& sheet : workbook) {
            sheets.push_back({{"name", sheet.name}, {"rowCount", sheet.rows.size()},
                {"columnCount", sheet.rows.empty() ? 0 : sheet.rows.front().size()}});
        }
        sendJson(response, 201, {{"fileId", cache.insert(std::move(workbook))},
                                 {"worksheets", std::move(sheets)}});
    } catch (const std::system_error&) {
        sendError(response, 500, "服务端无法保存上传的文件");
    } catch (const std::length_error& error) {
        sendError(response, 422, error.what());
    } catch (const std::exception&) {
        sendError(response, 422, "无法读取该工作簿，请检查文件是否损坏或加密");
    }
}

const ExcelParser::Worksheet* findSheet(const Workbook& workbook, const std::string& name)
{
    const auto sheet = std::find_if(workbook.begin(), workbook.end(),
        [&name](const auto& candidate) { return candidate.name == name; });
    return sheet == workbook.end() ? nullptr : &*sheet;
}

void preview(const httplib::Request& request, httplib::Response& response,
             WorkbookCache& cache)
{
    const auto workbook = cache.get(request.get_param_value("fileId"));
    if (!workbook) {
        return sendError(response, 404, "文件已失效，请重新上传");
    }
    const auto* sheet = findSheet(*workbook, request.get_param_value("worksheet"));
    if (!sheet) {
        return sendError(response, 404, "找不到该工作表");
    }
    const auto count = std::min<std::size_t>(30, sheet->rows.size());
    auto rows = json::array();
    for (std::size_t index = 0; index < count; ++index) {
        rows.push_back(sheet->rows[index]);
    }
    sendJson(response, 200, {{"rows", std::move(rows)}, {"rowCount", sheet->rows.size()}});
}

bool writeEvent(httplib::DataSink& sink, const char* name, const json& data)
{
    const std::string event = std::string("event: ") + name + "\ndata: " + data.dump() + "\n\n";
    return sink.write(event.data(), event.size());
}

void sendMessage(const httplib::Request& request, httplib::Response& response,
                 WorkbookCache& cache, const ModelConfig& model)
{
    if (request.get_header_value("Content-Type") != "application/json") {
        return sendError(response, 415, "请发送 JSON 消息");
    }
    if (request.body.size() > 16 * 1024) {
        return sendError(response, 413, "消息过长");
    }
    const auto data = json::parse(request.body, nullptr, false);
    if (!data.is_object() || !data.contains("fileId") || !data["fileId"].is_string() ||
        !data.contains("worksheet") || !data["worksheet"].is_string() ||
        !data.contains("question") || !data["question"].is_string()) {
        return sendError(response, 400, "需要提供文件、工作表和问题");
    }
    const auto question = data["question"].get<std::string>();
    if (question.size() > 4096 || question.find_first_not_of(" \t\r\n") == std::string::npos) {
        return sendError(response, 400, "请输入 4096 字节以内的非空问题");
    }
    const auto workbook = cache.get(data["fileId"].get<std::string>());
    if (!workbook) {
        return sendError(response, 404, "文件已失效，请重新上传");
    }
    const auto* sheet = findSheet(*workbook, data["worksheet"].get<std::string>());
    if (!sheet || sheet->rows.empty()) {
        return sendError(response, 422, "所选工作表没有可分析的数据");
    }
    auto rows = json(sheet->rows).dump();
    if (rows.size() > maxContext) {
        return sendError(response, 422, "工作表超出单次分析大小，请拆分后再上传");
    }
    if (model.name.empty()) {
        return sendError(response, 503, "服务端尚未配置模型，请设置 CHAT2EXCEL_MODEL");
    }
    response.set_header("Cache-Control", "no-store");
    response.set_header("X-Accel-Buffering", "no");
    response.set_chunked_content_provider("text/event-stream; charset=utf-8",
        [&model, question, sheetName = sheet->name, rows = std::move(rows)]
        (std::size_t, httplib::DataSink& sink) {
            const auto keepAlive = [&sink]() {
                constexpr char heartbeat[] = ": heartbeat\n\n";
                return sink.is_writable() && sink.write(heartbeat, sizeof(heartbeat) - 1);
            };
            if (!keepAlive()) {
                return false;
            }
            try {
                streamAnswer(model, question, sheetName, rows,
                    [&sink](const std::string& delta) {
                        return writeEvent(sink, "delta", {{"text", delta}});
                    }, keepAlive);
            } catch (const std::exception& error) {
                if (!sink.is_writable() || !writeEvent(sink, "error", {{"error", error.what()}})) {
                    return false;
                }
                sink.done();
                return true;
            }
            if (!writeEvent(sink, "done", json::object())) {
                return false;
            }
            sink.done();
            return true;
        });
}

void run()
{
    const auto host = env("CHAT2EXCEL_HOST", "127.0.0.1");
    const auto portText = env("CHAT2EXCEL_PORT", env("PORT", "8080"));
    std::size_t consumed = 0;
    const auto port = std::stoi(portText, &consumed);
    if (consumed != portText.size() || port < 1 || port > 65535) {
        throw std::invalid_argument("CHAT2EXCEL_PORT 必须是 1–65535");
    }
    const ModelConfig model{
        env("CHAT2EXCEL_MODEL_URL", "https://tokenrhythm.studio/v1/chat/completions"),
        env("CHAT2EXCEL_MODEL"),
        env("CHAT2EXCEL_API_KEY")
    };
    if ((model.endpoint.rfind("https://", 0) != 0 && model.endpoint.rfind("http://", 0) != 0) ||
        model.key.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument("请检查模型 URL 和 API 密钥配置");
    }
    const auto frontend = std::filesystem::path(env("CHAT2EXCEL_WEB_DIR", CHAT2EXCEL_WEB_DIR));
    if (!std::filesystem::is_regular_file(frontend / "index.html")) {
        throw std::runtime_error("找不到前端 index.html");
    }
    WorkbookCache cache;
    httplib::Server server;
    server.new_task_queue = [] { return new httplib::ThreadPool(4, 4, 16); };
    server.set_payload_max_length(maxUpload);
    server.set_default_headers({{"X-Content-Type-Options", "nosniff"}});
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (response.body.empty()) {
            sendError(response, response.status,
                response.status == 413 ? "文件不能超过 8 MiB" : "请求失败");
        }
    });
    server.Get("/", [&frontend](const httplib::Request&, httplib::Response& response) {
        response.set_file_content((frontend / "index.html").string(), "text/html; charset=utf-8");
    });
    for (const auto* asset : {"marked-18.4.2.umd.js", "purify-3.5.1.min.js"}) {
        const auto path = frontend / "vendor" / asset;
        server.Get(std::string("/vendor/") + asset,
            [path](const httplib::Request&, httplib::Response& response) {
                response.set_file_content(path.string(), "text/javascript; charset=utf-8");
            });
    }
    server.Get("/health", [&model](const httplib::Request&, httplib::Response& response) {
        sendJson(response, 200, {{"status", "ok"}, {"modelConfigured", !model.name.empty()}});
    });
    server.Post("/api/uploadFile", [&](const auto& req, auto& res) { upload(req, res, cache); });
    server.Get("/api/worksheet", [&](const auto& req, auto& res) { preview(req, res, cache); });
    server.Post("/api/sendMessage", [&](const auto& req, auto& res) {
        sendMessage(req, res, cache, model);
    });
    if (!server.bind_to_port(host, port)) {
        throw std::runtime_error("无法监听指定地址和端口");
    }
    std::cout << "Chat2ExcelEasy http://" << host << ':' << port << std::endl;
    if (!server.listen_after_bind()) {
        throw std::runtime_error("HTTP 服务意外停止");
    }
}
} // namespace

int main()
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        std::cerr << "无法初始化 libcurl\n";
        return EXIT_FAILURE;
    }
    int status = EXIT_SUCCESS;
    try {
        run();
    } catch (const std::exception& error) {
        std::cerr << "Chat2ExcelEasy: " << error.what() << '\n';
        status = EXIT_FAILURE;
    }
    curl_global_cleanup();
    return status;
}
