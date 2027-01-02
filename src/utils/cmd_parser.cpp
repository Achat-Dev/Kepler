// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "utils/cmd_parser.hpp"
#include "diagnostics/diagnostic.hpp"
#include "utils/ansi_codes.hpp"
#include "utils/assert.hpp"
#include "utils/log.hpp"
#include "utils/string_pool.hpp"
#include "utils/string_utils.hpp"
#include "version.hpp"
#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <asm-generic/ioctls.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace kepler {

    void CmdParseResult::update_highest_severity(DiagnosticCode diagnostic_code) {
        const DiagnosticSeverity diagnostic_severity = get_diagnostic_severity(diagnostic_code);
        if (diagnostic_severity > highest_diagnostic_severity) {
            highest_diagnostic_severity = diagnostic_severity;
        }
    }

    bool CmdParseResult::contains_errors() const {
        return highest_diagnostic_severity >= DiagnosticSeverity::Error;
    }

    CmdParseResult CmdParser::parse(int argc, char** argv) {
        if (argc == 1) {
            // No option given, so just set the help option to true if it exists
            const StringId help_id = StringPool::get().store("help");
            CmdOption* help_option = find_option(help_id);
            if (help_option != nullptr) {
                const auto set_result = help_option->set_value({"true"}, help_option, 0);
                KPL_ASSERT_THAT(set_result.has_value());
            }
            return {};
        }

        // Save original args for diagnostics
        for (int i = 0; i < argc; i++) {
            original_args.push_back(std::string(argv[i]));
        }

        // Parse args
        CmdParseResult parse_result;
        int index = 1; // 1 because the first arg is the program name
        while (index < argc) {
            const std::string arg(argv[index]);
            // Find option
            CmdOption* option;
            if (arg.starts_with("--") && arg.size() > 2) {
                const StringId long_arg_name_id = StringPool::get().store(arg.substr(2));
                option = find_option(long_arg_name_id);
            } else if (arg.starts_with('-') && arg.size() == 2) {
                option = find_option(arg[1]);
            }
            if (option == nullptr) {
                const DiagnosticCode diagnostic_code = DiagnosticCode::UnknownCmdOption;
                parse_result.update_highest_severity(diagnostic_code);
                parse_result.diagnostics.push_back(Diagnostic{
                    .code = diagnostic_code,
                    .message = std::format("Unknown cmd option '{}'\n{}", arg, get_arg_string_with_highlighted_error({index}, diagnostic_code)),
                });
                recover(argc, argv, index);
                continue;
            }

            // Check if option was already used
            if (option->original_arg_index != -1) {
                const DiagnosticCode diagnostic_code = DiagnosticCode::CmdOptionUsedTooOften;
                parse_result.update_highest_severity(diagnostic_code);
                parse_result.diagnostics.push_back(Diagnostic{
                    .code = diagnostic_code,
                    .message = std::format("Cmd option '-{}/--{}' can only be used once\n{}",
                        option->short_name,
                        StringPool::get().lookup(option->long_name_id),
                        get_arg_string_with_highlighted_error({option->original_arg_index, index}, diagnostic_code)),
                });
                recover(argc, argv, index);
                continue;
            }
            option->original_arg_index = index;

            // Set the option value
            switch (option->value_kind) {
                case CmdOptionValueKind::NoValue: {
                    const auto option_parse_result = parse_no_value_option(option, argc, argv, index);
                    if (!option_parse_result.has_value()) {
                        const Diagnostic& diagnostic = option_parse_result.error();
                        parse_result.update_highest_severity(diagnostic.code);
                        parse_result.diagnostics.push_back(std::move(diagnostic));
                    }
                    break;
                }
                case CmdOptionValueKind::OneValue: {
                    const auto option_parse_result = parse_one_value_option(option, argc, argv, index);
                    if (!option_parse_result.has_value()) {
                        const Diagnostic& diagnostic = option_parse_result.error();
                        parse_result.update_highest_severity(diagnostic.code);
                        parse_result.diagnostics.push_back(std::move(diagnostic));
                    }
                    break;
                }
                case CmdOptionValueKind::List: {
                    const auto option_parse_result = parse_list_option(option, argc, argv, index);
                    if (!option_parse_result.has_value()) {
                        for (const Diagnostic& diagnostic : option_parse_result.error()) {
                            parse_result.update_highest_severity(diagnostic.code);
                        }
                        parse_result.diagnostics.append_range(std::move(option_parse_result.error()));
                    }
                    break;
                }
            }

            index += 1;
        }

        return parse_result;
    }

    std::string CmdParser::get_help() const {
        // Get console width (default to 80)
        uint32_t console_width = 80;
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO csbi{};
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            console_width = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        }
#else
        struct winsize ws{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
            console_width = ws.ws_col;
        }
#endif

        // Create the help string
        std::string result = std::format("{} (version {}.{}.{})\n",
            StringPool::get().lookup(program_description_id),
            version.major,
            version.minor,
            version.patch);
        result += std::format("Usage:\n    kepler [OPTIONS]\n\nAvailable options:\n");
        for (const CmdOption& option : options) {
            result += std::format("    -{},--{}", option.short_name, StringPool::get().lookup(option.long_name_id));
            switch (option.value_kind) {
                case CmdOptionValueKind::NoValue:
                    result += '\n';
                    break;
                case CmdOptionValueKind::OneValue:
                    result += " <arg>\n";
                    break;
                case CmdOptionValueKind::List:
                    result += " <args...>\n";
                    break;
            }
            result += get_indent_wrapped_text(StringPool::get().lookup(option.description_id), console_width, "        ");
            if (!result.ends_with('\n')) {
                result += '\n';
            }
        }

        // Remove trailing whitespaces and newlines
        str_trim_end(result);
        return result;
    }

    // TODO (improvement): Performance can be improved by using dictionaries
    CmdOption* CmdParser::find_option(char short_name) {
        for (CmdOption& option : options) {
            if (option.short_name == short_name) {
                return &option;
            }
        }
        return nullptr;
    }

    CmdOption* CmdParser::find_option(StringId long_name_id) {
        for (CmdOption& option : options) {
            if (option.long_name_id == long_name_id) {
                return &option;
            }
        }
        return nullptr;
    }

    void CmdParser::recover(int argc, char** argv, int& index) const {
        // Always increment the index avoid getting stuck on the current argv
        index += 1;
        while (index < argc) {
            const std::string arg(argv[index]);
            if (arg.starts_with("--") && arg.size() > 2) {
                return;
            } else if (arg.starts_with('-') && arg.size() == 2) {
                return;
            }
            index += 1;
        }
    }

    std::expected<void, Diagnostic> CmdParser::parse_no_value_option(CmdOption* option, int argc, char** argv, int& index) {
        KPL_ASSERT_NOT_NULLPTR(option);
        KPL_ASSERT_THAT(index >= 0);
        KPL_ASSERT_THAT(index < argc);
        const auto set_result = option->set_value({"true"}, option, index);
        if (!set_result.has_value()) {
            return std::unexpected(set_result.error());
        }
        if (index < argc - 1) {
            if (argv[index + 1][0] != '-') {
                const DiagnosticCode diagnostic_code = DiagnosticCode::InvalidCmdOptionValue;
                return std::unexpected(Diagnostic{
                    .code = diagnostic_code,
                    .message = std::format("Cmd option '-{}/--{}' doesn't take a value\n{}",
                        option->short_name,
                        StringPool::get().lookup(option->long_name_id),
                        get_arg_string_with_highlighted_error({index}, diagnostic_code)),
                });
            }
        }
        return {};
    }

    std::expected<void, Diagnostic> CmdParser::parse_one_value_option(CmdOption* option, int argc, char** argv, int& index) {
        KPL_ASSERT_NOT_NULLPTR(option);
        KPL_ASSERT_THAT(index >= 0);
        KPL_ASSERT_THAT(index < argc);
        const auto missing_value_result = check_for_missing_value(option, argc, argv, index);
        if (!missing_value_result.has_value()) {
            return std::unexpected(missing_value_result.error());
        }
        const auto set_result = option->set_value({std::string(argv[index])}, option, index);
        if (!set_result.has_value()) {
            return std::unexpected(set_result.error());
        }

        if (index + 1 <= argc - 1) {
            if (argv[index + 1][0] != '-') {
                std::vector<int> faulty_arg_indices{option->original_arg_index, index};
                index += 1;
                while (index < argc) {
                    if (argv[index][0] == '-') {
                        break;
                    }
                    faulty_arg_indices.push_back(index);
                    index += 1;
                }
                const int faulty_arg_count = faulty_arg_indices.size() - 1; // -1 because the option itself is also part of the vector
                const DiagnosticCode diagnostic_code = DiagnosticCode::InvalidCmdOptionValue;
                return std::unexpected(Diagnostic{
                    .code = diagnostic_code,
                    .message = std::format("Cmd option '-{}/--{}' only takes one value, received {} values\n{}",
                        option->short_name,
                        StringPool::get().lookup(option->long_name_id),
                        faulty_arg_count,
                        get_arg_string_with_highlighted_error(std::move(faulty_arg_indices), diagnostic_code)),
                });
            }
        }
        return {};
    }

    std::expected<void, std::vector<Diagnostic>> CmdParser::parse_list_option(CmdOption* option, int argc, char** argv, int& index) {
        KPL_ASSERT_NOT_NULLPTR(option);
        KPL_ASSERT_THAT(index >= 0);
        KPL_ASSERT_THAT(index < argc);
        const auto missing_value_result = check_for_missing_value(option, argc, argv, index);
        if (!missing_value_result.has_value()) {
            return std::unexpected(std::vector<Diagnostic>{missing_value_result.error()});
        }

        std::vector<Diagnostic> diagnostics;
        std::vector<std::string> args;
        std::unordered_set<std::string> encountered_args;
        while (index < argc) {
            if (argv[index][0] == '-') {
                break;
            }
            const std::string arg(argv[index]);
            if (encountered_args.contains(arg)) {
                const DiagnosticCode diagnostic_code = DiagnosticCode::DuplicateInCmdListOption;
                diagnostics.push_back(Diagnostic{
                    .code = diagnostic_code,
                    .message = std::format("Duplicate value '{}' encountered in cmd list option '-{}/--{}'. The duplicate is skipped, but consider removing it.\n{}",
                        arg,
                        option->short_name,
                        StringPool::get().lookup(option->long_name_id),
                        get_arg_string_with_highlighted_error({index}, diagnostic_code)),
                });
                index += 1;
                continue;
            }
            args.push_back(arg);
            encountered_args.emplace(std::move(arg));
            index += 1;
        }
        const auto set_result = option->set_value({args}, option, index);
        if (!set_result.has_value()) {
            diagnostics.push_back(set_result.error());
        }
        index -= 1; // Go back one because otherwise one argument will be skipped
        if (!diagnostics.empty()) {
            return std::unexpected(std::move(diagnostics));
        }
        return {};
    }

    std::expected<void, Diagnostic> CmdParser::check_for_missing_value(CmdOption* option, int argc, char** argv, int& index) {
        KPL_ASSERT_NOT_NULLPTR(option);
        KPL_ASSERT_THAT(index >= 0);
        KPL_ASSERT_THAT(index < argc);
        if (index == argc - 1) {
            const DiagnosticCode diagnostic_code = DiagnosticCode::MissingCmdOptionValue;
            return std::unexpected(Diagnostic{
                .code = diagnostic_code,
                .message = std::format("Cmd option '-{}'/'--{}' needs a value\n{}",
                    option->short_name,
                    StringPool::get().lookup(option->long_name_id),
                    get_arg_string_with_highlighted_error({index}, diagnostic_code)),
            });
        }

        index += 1;
        if (argv[index][0] == '-') {
            const DiagnosticCode diagnostic_code = DiagnosticCode::MissingCmdOptionValue;
            return std::unexpected(Diagnostic{
                .code = diagnostic_code,
                .message = std::format("Cmd option '-{}'/'--{}' needs a value\n{}",
                    option->short_name,
                    StringPool::get().lookup(option->long_name_id),
                    get_arg_string_with_highlighted_error({index - 1}, diagnostic_code)),
            });
        }
        return {};
    }

    std::string CmdParser::get_arg_string_with_highlighted_error(std::vector<int> indices_to_highlight, DiagnosticCode diagnostic_code) {
        KPL_ASSERT_THAT(!indices_to_highlight.empty());
        const std::string prefix = std::string(log::last_indented) + "Used command: ";
        std::string command = prefix + original_args[0];
        std::string arrows = std::string(strlen_utf8(prefix) + strlen_utf8(original_args[0]), ' ');
        int last_arrow_index = -1;
        for (int i = 1; i < original_args.size(); i++) {
            if (std::find(indices_to_highlight.begin(), indices_to_highlight.end(), i) == indices_to_highlight.end()) {
                command += ' ' + original_args[i];
                arrows += std::string(strlen_utf8(original_args[i]) + 1, ' '); // +1 for the space
            } else {
                const DiagnosticSeverity severity = get_diagnostic_severity(diagnostic_code);
                const std::string severity_highlight = get_diagnostic_console_highlighting(severity);
                command += std::format(" {}{}{}", severity_highlight, original_args[i], ansi_codes::reset);
                if (last_arrow_index == i - 1) {
                    // Both the last and this arg are errors, so also highlight the space between (that's the reson for +1)
                    arrows += std::format("{}{}{}", std::move(severity_highlight), std::string(strlen_utf8(original_args[i]) + 1, '^'), ansi_codes::reset);
                } else {
                    arrows += std::format(" {}{}{}", std::move(severity_highlight), std::string(strlen_utf8(original_args[i]), '^'), ansi_codes::reset);
                }
                last_arrow_index = i;
            }
        }
        return command + '\n' + arrows;
    }

    std::string CmdParser::get_indent_wrapped_text(const std::string& text, uint32_t width, const std::string& indent) const {
        KPL_ASSERT_THAT(!text.empty());
        KPL_ASSERT_THAT(width > 0);
        std::string result;
        const uint32_t indent_size = indent.size();
        uint32_t current_width = 0;
        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line)) {
            result += indent;
            current_width = indent_size;
            if (current_width + line.size() + 1 <= width) { // +1 for newline character
                result += line + '\n';
            } else {
                std::istringstream words(line);
                std::string word;
                while (std::getline(words, word, ' ')) {
                    const uint32_t word_size = word.size() + 1; // +1 for the extra space after the word
                    if (current_width + word_size <= width) {
                        result += word + ' ';
                        current_width += word_size;
                    } else {
                        result += '\n' + indent + word + ' ';
                        current_width = indent_size + word_size;
                    }
                }
                result += '\n';
            }
        }
        return result;
    }

}
