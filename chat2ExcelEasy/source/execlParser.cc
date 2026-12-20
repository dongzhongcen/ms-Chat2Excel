#include "execlParser.h"

#include <OpenXLSX.hpp>
#include <log.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

void openWorkbook(OpenXLSX::XLDocument& document, const std::string& filePath)
{
    auto extension = std::filesystem::u8path(filePath).extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](char character) {
        return character >= 'A' && character <= 'Z'
            ? static_cast<char>(character - 'A' + 'a')
            : character;
    });
    if (extension != ".xlsx") {
        throw std::invalid_argument("仅支持 .xlsx 工作簿");
    }
    try {
        document.open(filePath);
    } catch (const std::runtime_error& error) {
        // OpenXLSX 的压缩层和工作簿层可能抛出不同类型的异常。
        throw std::runtime_error(std::string("无法打开 Excel 工作簿: ") + error.what());
    }
}

void appendField(std::string& output, const std::string& field)
{
    if (field.find_first_of(",\"\r\n") == std::string::npos) {
        output += field;
        return;
    }

    // 双引号包裹字段，字段内的双引号成对写出，避免内容改变逻辑行列数。
    output += '"';
    for (const char character : field) {
        if (character == '"') {
            output += '"';
        }
        output += character;
    }
    output += '"';
}

std::string cellText(OpenXLSX::XLCellValue& value)
{
    if (value.type() == OpenXLSX::XLValueType::Empty) {
        return {};
    }
    if (value.type() != OpenXLSX::XLValueType::Float) {
        return value.getString();
    }

    // 使用独立于系统区域设置的高精度表示，保留较小的小数和有效位。
    std::ostringstream number;
    number.imbue(std::locale::classic());
    number << std::setprecision(std::numeric_limits<double>::max_digits10)
           << value.get<double>();
    return number.str();
}

void logError(const char* operation, const std::exception& error)
{
    if (const auto logger = bitelog::g_logger) {
        logger->error("ExcelParser {}失败: {}", operation, error.what());
    }
}

} // namespace

std::vector<ExcelParser::Worksheet> ExcelParser::readWorkbook(const std::string& filePath)
{
    constexpr std::size_t maxSheets = 32;
    constexpr std::size_t maxRows = 10000;
    constexpr std::size_t maxColumns = 128;
    std::size_t remainingCells = 100000;
    std::size_t remainingText = 512 * 1024;
    OpenXLSX::XLDocument document;
    openWorkbook(document, filePath);
    auto workbook = document.workbook();
    const auto names = workbook.worksheetNames();
    if (names.size() > maxSheets) {
        throw std::length_error("工作簿最多支持 32 张工作表");
    }
    std::vector<Worksheet> result;
    for (const auto& name : names) {
        const auto worksheet = workbook.worksheet(name);
        const std::size_t rowCount = worksheet.rowCount();
        const std::size_t columnCount = worksheet.columnCount();
        if (rowCount > maxRows || columnCount > maxColumns ||
            (columnCount != 0 && rowCount > remainingCells / columnCount)) {
            throw std::length_error("工作表超出行列或单元格上限，请缩小表格后重试");
        }
        remainingCells -= rowCount * columnCount;
        Worksheet data{name, {}};
        if (rowCount == 0 || columnCount == 0) {
            result.push_back(std::move(data));
            continue;
        }
        auto rows = worksheet.rows();
        auto row = rows.begin();
        bool hasValue = false;
        for (std::size_t index = 0; index < rowCount; ++index, ++row) {
            auto& fields = data.rows.emplace_back(columnCount);
            if (!row.rowExists()) {
                continue;
            }
            std::vector<OpenXLSX::XLCellValue> values = row->values();
            for (std::size_t column = 0; column < std::min(columnCount, values.size()); ++column) {
                auto& field = fields[column];
                field = cellText(values[column]);
                if (field.size() > remainingText) {
                    throw std::length_error("工作簿文本过多，请缩小表格后重试");
                }
                remainingText -= field.size();
                hasValue = hasValue || !field.empty();
            }
        }
        if (!hasValue) {
            data.rows.clear();
        }
        result.push_back(std::move(data));
    }
    return result;
}

std::vector<std::string> ExcelParser::getWorksheetNames(const std::string& filePath)
{
    try {
        OpenXLSX::XLDocument document;
        openWorkbook(document, filePath);
        return document.workbook().worksheetNames();
    } catch (const std::exception& error) {
        logError("读取工作表列表", error);
        throw;
    }
}

std::string ExcelParser::getWorksheetData(const std::string& filePath,
                                          const std::string& worksheetName)
{
    try {
        OpenXLSX::XLDocument document;
        openWorkbook(document, filePath);
        auto workbook = document.workbook();
        if (!workbook.worksheetExists(worksheetName)) {
            throw std::invalid_argument("找不到工作表: " + worksheetName);
        }
        const auto worksheet = workbook.worksheet(worksheetName);
        const auto rowCount = worksheet.rowCount();
        const auto columnCount = worksheet.columnCount();
        if (rowCount == 0 || columnCount == 0) {
            return {};
        }

        std::string output;
        auto rows = worksheet.rows();
        auto row = rows.begin();
        for (std::uint32_t rowNumber = 1; rowNumber <= rowCount; ++rowNumber, ++row) {
            if (rowNumber > 1) {
                output += '\n';
            }
            std::vector<OpenXLSX::XLCellValue> values;
            if (row.rowExists()) {
                values = row->values();
            }
            for (std::size_t column = 0; column < columnCount; ++column) {
                if (column > 0) {
                    output += ',';
                }
                // 补齐每行尾部缺少的单元格。单列空记录显式加引号，避免丢失行。
                const auto field = column < values.size() ? cellText(values[column]) : std::string{};
                if (columnCount == 1 && field.empty()) {
                    output += "\"\"";
                } else {
                    appendField(output, field);
                }
            }
        }
        return output;
    } catch (const std::exception& error) {
        logError("读取工作表数据", error);
        throw;
    }
}
