#pragma once

#include <string>
#include <vector>

/// 从 .xlsx 工作簿读取工作表名称，并将工作表导出为逗号分隔文本。
class ExcelParser final {
public:
    struct Worksheet {
        std::string name;
        std::vector<std::vector<std::string>> rows;
    };

    /// 读取用于网页分析的工作簿。超出行列、单元格或文本预算时抛出 length_error。
    static std::vector<Worksheet> readWorkbook(const std::string& filePath);

    /// @param filePath Excel 工作簿的路径。
    /// @return 按工作簿顺序排列的工作表名称。
    /// @throws std::invalid_argument 文件路径的扩展名不是 .xlsx。
    /// @throws std::runtime_error 工作簿无法打开或读取。
    static std::vector<std::string> getWorksheetNames(const std::string& filePath);

    /// @param filePath Excel 工作簿的路径。
    /// @param worksheetName 要读取的工作表名称，区分大小写。
    /// @return 从 A1 开始的工作表矩形区域。空工作表返回空字符串。
    /// @throws std::invalid_argument 文件扩展名不受支持或指定工作表不存在。
    /// @throws std::runtime_error 工作簿或单元格无法读取。
    static std::string getWorksheetData(const std::string& filePath,
                                        const std::string& worksheetName);

private:
    ExcelParser() = delete;
};
