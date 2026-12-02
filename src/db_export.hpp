#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <map>
#include <sqlite3.h>

// Подключение системных заголовков для создания папок без std::filesystem
#ifdef _WIN32
    #include <direct.h>
#else
    #include <sys/stat.h>
    #include <sys/types.h>
#endif

// Кроссплатформенная функция создания директории
void createDirectory(const std::string& dirName) {
#ifdef _WIN32
    _mkdir(dirName.c_str());
#else
    mkdir(dirName.c_str(), 0755);
#endif
}

// Универсальная структура записи
struct Record {
    std::map<std::string, std::string> flatFields;
    std::map<std::string, std::map<std::string, std::string>> nestedFields;
};

// Экранирование спецсимволов для JSON и YAML
std::string escapeString(const std::string& s) {
    std::string res;
    for (char c : s) {
        if (c == '"') res += "\\\"";
        else if (c == '\\') res += "\\\\";
        else if (c == '\n') res += "\\n";
        else res += c;
    }
    return res;
}

// Экранирование спецсимволов для XML
std::string escapeXml(const std::string& s) {
    std::string res;
    for (char c : s) {
        switch (c) {
            case '&':  res += "&amp;"; break;
            case '<':  res += "&lt;"; break;
            case '>':  res += "&gt;"; break;
            case '"':  res += "&quot;"; break;
            case '\'': res += "&apos;"; break;
            default:   res += c; break;
        }
    }
    return res;
}

// 1. Универсальное извлечение данных из SQLite
std::vector<Record> fetchRecords(sqlite3* db, const std::string& query) {
    std::vector<Record> records;
    sqlite3_stmt* stmt;

    if (sqlite3_prepare_v2(db, query.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "Ошибка SQL: " << sqlite3_errmsg(db) << std::endl;
        return records;
    }

    int colCount = sqlite3_column_count(stmt);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Record rec;
        for (int i = 0; i < colCount; ++i) {
            std::string colName = sqlite3_column_name(stmt, i);
            const unsigned char* valText = sqlite3_column_text(stmt, i);
            std::string val = valText ? reinterpret_cast<const char*>(valText) : "null";

            size_t dotPos = colName.find('.');
            if (dotPos != std::string::npos) {
                std::string group = colName.substr(0, dotPos);
                std::string subKey = colName.substr(dotPos + 1);
                rec.nestedFields[group][subKey] = val;
            } else {
                rec.flatFields[colName] = val;
            }
        }
        records.push_back(rec);
    }
    sqlite3_finalize(stmt);
    return records;
}

// 2. Экспорт в JSON
void exportJson(const std::vector<Record>& records, const std::string& path) {
    std::ofstream out(path);
    out << "[\n";
    for (size_t i = 0; i < records.size(); ++i) {
        out << "  {\n";
        std::vector<std::string> lines;
        for (const auto& [k, v] : records[i].flatFields) {
            lines.push_back("    \"" + k + "\": \"" + escapeString(v) + "\"");
        }
        for (const auto& [group, subMap] : records[i].nestedFields) {
            std::string block = "    \"" + group + "\": {\n";
            size_t count = 0;
            for (const auto& [sk, sv] : subMap) {
                block += "      \"" + sk + "\": \"" + escapeString(sv) + "\"" + (++count < subMap.size() ? "," : "") + "\n";
            }
            block += "    }";
            lines.push_back(block);
        }
        for (size_t j = 0; j < lines.size(); ++j) {
            out << lines[j] << (j + 1 < lines.size() ? "," : "") << "\n";
        }
        out << "  }" << (i + 1 < records.size() ? "," : "") << "\n";
    }
    out << "]\n";
}

// 3. Экспорт в CSV
void exportCsv(const std::vector<Record>& records, const std::string& path) {
    if (records.empty()) return;
    std::ofstream out(path);
    
    // Формирование заголовков по первой записи
    std::vector<std::string> headers;
    for (const auto& [k, _] : records[0].flatFields) {
        headers.push_back(k);
    }
    for (const auto& [group, subMap] : records[0].nestedFields) {
        for (const auto& [sk, _] : subMap) {
            headers.push_back(group + "_" + sk);
        }
    }
    for (size_t i = 0; i < headers.size(); ++i) {
        out << headers[i] << (i + 1 < headers.size() ? "," : "\n");
    }

    // Запись строк данных
    for (const auto& rec : records) {
        std::vector<std::string> row;
        for (const auto& [_, v] : rec.flatFields) {
            row.push_back("\"" + escapeString(v) + "\"");
        }
        for (const auto& [_, subMap] : rec.nestedFields) {
            for (const auto& [__, sv] : subMap) {
                row.push_back("\"" + escapeString(sv) + "\"");
            }
        }
        for (size_t i = 0; i < row.size(); ++i) {
            out << row[i] << (i + 1 < row.size() ? "," : "\n");
        }
    }
}

// 4. Экспорт в XML
void exportXml(const std::vector<Record>& records, const std::string& path, const std::string& rootTag = "items", const std::string& itemTag = "item") {
    std::ofstream out(path);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<" << rootTag << ">\n";
    for (const auto& rec : records) {
        out << "  <" << itemTag << ">\n";
        for (const auto& [k, v] : rec.flatFields) {
            out << "    <" << k << ">" << escapeXml(v) << "</" << k << ">\n";
        }
        for (const auto& [group, subMap] : rec.nestedFields) {
            out << "    <" << group << ">\n";
            for (const auto& [sk, sv] : subMap) {
                out << "      <" << sk << ">" << escapeXml(sv) << "</" << sk << ">\n";
            }
            out << "    </" << group << ">\n";
        }
        out << "  </" << itemTag << ">\n";
    }
    out << "</" << rootTag << ">\n";
}

// 5. Экспорт в YAML
void exportYaml(const std::vector<Record>& records, const std::string& path) {
    std::ofstream out(path);
    for (const auto& rec : records) {
        bool first = true;
        for (const auto& [k, v] : rec.flatFields) {
            out << (first ? "- " : "  ") << k << ": \"" << escapeString(v) << "\"\n";
            first = false;
        }
        for (const auto& [group, subMap] : rec.nestedFields) {
            out << (first ? "- " : "  ") << group << ":\n";
            first = false;
            for (const auto& [sk, sv] : subMap) {
                out << "    " << sk << ": \"" << escapeString(sv) << "\"\n";
            }
        }
    }
}

int main_export() {
    sqlite3* db;
    sqlite3_open(":memory:", &db);
    
    // Подключите ваш заголовочный файл с initDb и раскомментируйте строку ниже:
    // sqlite3_exec(db, initDb.c_str(), nullptr, nullptr, nullptr);

    std::string sql = R"(
        SELECT 
            u.user_id, 
            u.username, 
            u.password_hash, 
            r.user_role AS "role.user_role", 
            r.name AS "role.name"
        FROM USER_data u
        LEFT JOIN USER_ROLE r ON u.user_role = r.user_role;
    )";

    auto data = fetchRecords(db, sql);

    // Создание папки out без std::filesystem
    createDirectory("out");

    exportJson(data, "out/data.json");
    exportCsv(data, "out/data.csv");
    exportXml(data, "out/data.xml", "users", "user");
    exportYaml(data, "out/data.yaml");

    sqlite3_close(db);
    std::cout << "Экспорт успешно завершен в папку out/\n";
    return 0;
}

