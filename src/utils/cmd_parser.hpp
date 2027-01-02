// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "diagnostics/diagnostic.hpp"
#include "utils/assert.hpp"
#include "utils/string_pool.hpp"
#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace kepler {

    enum class CmdOptionValueKind {
        NoValue,
        OneValue,
        List,
    };

    struct CmdOption {
        char short_name = ' ';
        StringId long_name_id;
        StringId description_id;
        CmdOptionValueKind value_kind;
        int original_arg_index = -1;

        std::function<std::expected<void, Diagnostic>(const std::vector<std::string>&, const CmdOption*, int)> set_value;
    };

    struct CmdParseResult {
        std::vector<Diagnostic> diagnostics;

        void update_highest_severity(DiagnosticCode diagnostic_code);
        bool contains_errors() const;

    private:
        DiagnosticSeverity highest_diagnostic_severity = DiagnosticSeverity::Note;
    };

    template <typename T>
    struct is_vector : std::false_type {};

    template <typename T, typename Alloc>
    struct is_vector<std::vector<T, Alloc>> : std::true_type {
        using value_type = T;
    };

    class CmdParser {
    public:
        CmdParser(std::string program_description)
            : program_description_id(StringPool::get().store(std::move(program_description))) {}

        CmdParseResult parse(int argc, char** argv);
        std::string get_help() const;

        template <typename T>
        void add_option(T* value, char short_name, std::string long_name, std::string description) {
            KPL_ASSERT_NOT_NULLPTR(value);
            KPL_ASSERT_THAT(find_option(short_name) == nullptr, "Option '-{}' is already added", short_name);
            const StringId long_name_id = StringPool::get().store(long_name);
            KPL_ASSERT_THAT(find_option(long_name_id) == nullptr, "Option '--{}' is already added", long_name);

            CmdOptionValueKind value_kind = CmdOptionValueKind::OneValue;
            if constexpr (std::is_same_v<T, bool>) {
                value_kind = CmdOptionValueKind::NoValue;
            } else if constexpr (kepler::is_vector<std::remove_cvref_t<T>>::value) {
                using vector_type = typename kepler::is_vector<std::remove_cvref_t<T>>::value_type;
                if constexpr (kepler::is_vector<std::remove_cvref_t<vector_type>>::value) {
                    KPL_ASSERT_THAT(true, "Cmd option '{}' is a nested vector", long_name);
                }
                value_kind = CmdOptionValueKind::List;
            }

            options.push_back(CmdOption{
                .short_name = short_name,
                .long_name_id = long_name_id,
                .description_id = StringPool::get().store(std::move(description)),
                .value_kind = value_kind,
                .original_arg_index = -1,
                .set_value = [this, value](const std::vector<std::string>& args, const CmdOption* option, int value_arg_index) {
                    return set_value(*value, args, option, value_arg_index);
                }});
        }

    private:
        const StringId program_description_id;
        std::vector<std::string> original_args;
        std::vector<CmdOption> options;

        CmdOption* find_option(char short_name);
        CmdOption* find_option(StringId long_name_id);
        void recover(int argc, char** argv, int& index) const;
        std::expected<void, Diagnostic> parse_no_value_option(CmdOption* option, int argc, char** argv, int& index);
        std::expected<void, Diagnostic> parse_one_value_option(CmdOption* option, int argc, char** argv, int& index);
        std::expected<void, std::vector<Diagnostic>> parse_list_option(CmdOption* option, int argc, char** argv, int& index);
        std::expected<void, Diagnostic> check_for_missing_value(CmdOption* option, int argc, char** argv, int& index);
        std::string get_arg_string_with_highlighted_error(std::vector<int> indices_to_highlight, DiagnosticCode diagnostic_code);
        std::string get_indent_wrapped_text(const std::string& text, uint32_t width, const std::string& indent) const;

        template <typename T>
            requires std::is_integral_v<T> || std::is_floating_point_v<T>
        bool try_parse(const std::string& text, T& value) {
            const auto [ptr, error_code] = std::from_chars(text.data(), text.data() + text.size(), value);
            return error_code == std::errc{} && ptr == text.data() + text.size();
        }

        template <typename T>
        std::expected<void, Diagnostic> set_value(T& value, const std::vector<std::string>& args, const CmdOption* option, int value_arg_index) {
            KPL_ASSERT_THAT(args.size() > 0);
            KPL_ASSERT_NOT_NULLPTR(option);
            if constexpr (std::is_same_v<T, bool>) {
                KPL_ASSERT_THAT(args.size() == 1);
                KPL_ASSERT_THAT(args[0] == "true");
                value = true;
            } else if constexpr (is_vector<T>::value) {
                using TValueType = typename is_vector<T>::value_type;
                for (const auto& arg : args) {
                    const auto result = parse_value<TValueType>(arg, option, value_arg_index);
                    if (!result.has_value()) {
                        return std::unexpected(result.error());
                    }
                    value.push_back(*result);
                }
            } else {
                KPL_ASSERT_THAT(args.size() == 1);
                const auto result = parse_value<T>(args[0], option, value_arg_index);
                if (!result.has_value()) {
                    return std::unexpected(result.error());
                }
                value = *result;
            }
            return {};
        }

        template <typename T>
        std::expected<T, Diagnostic> parse_value(const std::string& text, const CmdOption* option, int value_arg_index) {
            KPL_ASSERT_THAT(!text.empty());
            KPL_ASSERT_NOT_NULLPTR(option);
            if constexpr (std::is_same_v<T, std::string>) {
                return text;
            } else if constexpr (std::is_same_v<T, std::filesystem::path>) {
                return std::filesystem::path(text);
            } else if constexpr (std::is_integral_v<T> || std::is_floating_point_v<T>) {
                T result{};
                if (!try_parse(text, result)) {
                    const DiagnosticCode diagnostic_code = DiagnosticCode::InvalidCmdOptionValue;
                    return std::unexpected(Diagnostic{
                        .code = diagnostic_code,
                        .message = std::format("Cmd option '-{}/--{}' needs an integer value, but given value '{}' is not an integer\n{}",
                            option->short_name,
                            StringPool::get().lookup(option->long_name_id),
                            text,
                            get_arg_string_with_highlighted_error({option->original_arg_index, value_arg_index}, diagnostic_code)),
                    });
                }
                return result;
            }
            KPL_ASSERT_UNREACHABLE("Missing parse arg implementation for type '{}'", typeid(T).name());
        }
    };
}
