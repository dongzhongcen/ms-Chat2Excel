#include "execlParser.h"

#include <OpenXLSX.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void createWorkbook(const std::string& path)
{
    OpenXLSX::XLDocument document;
    document.create(path, false);
    auto workbook = document.workbook();
    auto sheet = workbook.worksheet(1);
    sheet.setName("数据");
    sheet.cell("A1").value() = "标题";
    sheet.cell("C1").value() = "a,b";
    sheet.cell("B3").value() = "带\"引号\"\n换行";
    sheet.cell("C3").value() = 1.25;
    workbook.addWorksheet("空表");
    document.save();
}

void verifyWorkbook(const std::string& path)
{
    require(ExcelParser::getWorksheetNames(path) == std::vector<std::string>{"数据", "空表"},
            "Worksheet names or order changed");
    const auto workbook = ExcelParser::readWorkbook(path);
    require(workbook.size() == 2 && workbook[0].name == "数据" && workbook[1].name == "空表",
            "Parsed workbook lost worksheet names");
    const std::vector<std::vector<std::string>> expected{
        {"标题", "", "a,b"}, {"", "", ""}, {"", "带\"引号\"\n换行", "1.25"}
    };
    require(workbook[0].rows == expected, "Worksheet values, blanks, or row order changed");
    require(workbook[1].rows.empty(), "An empty worksheet produced data");
    require(ExcelParser::getWorksheetData(path, "数据") ==
            "标题,,\"a,b\"\n,,\n,\"带\"\"引号\"\"\n换行\",1.25",
            "CSV did not preserve quoted fields and empty cells");
    try {
        ExcelParser::getWorksheetData(path, "不存在");
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("A missing worksheet was accepted");
}
} // namespace

int main()
{
    try {
        auto temporary = (std::filesystem::temp_directory_path() / "chat2excel-test-XXXXXX").string();
        if (!mkdtemp(temporary.data())) {
            throw std::runtime_error("Could not create a temporary fixture directory");
        }
        struct Cleanup {
            std::filesystem::path path;
            ~Cleanup() {
                std::error_code error;
                std::filesystem::remove_all(path, error);
            }
        } cleanup{temporary};
        const auto path = (cleanup.path / "fixture.xlsx").string();
        createWorkbook(path);
        verifyWorkbook(path);
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
