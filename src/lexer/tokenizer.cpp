// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2025 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "lexer/tokenizer.hpp"
#include "diagnostics/diagnostic.hpp"
#include "diagnostics/diagnostic_sink.hpp"
#include "diagnostics/source_location.hpp"
#include "io/file.hpp"
#include "lexer/integer_format_kind.hpp"
#include "lexer/operator_kind.hpp"
#include "lexer/token.hpp"
#include "utils/assert.hpp"
#include "utils/string_pool.hpp"
#include "utils/string_utils.hpp"
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <format>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kepler {

    std::unordered_map<StringId, Token> Tokenizer::keyword_map;

    Tokenizer::Tokenizer(const File* file, DiagnosticSink& diagnostic_sink)
        : file(file), diagnostic_sink(diagnostic_sink) {
        KPL_ASSERT_NOT_NULLPTR(file);
        if (keyword_map.empty()) {
            register_keyword("module", TokenKind::Module);
            register_keyword("import", TokenKind::Import);
            register_keyword("export", TokenKind::Export);
            register_keyword("extern", TokenKind::Extern);
            register_keyword("struct", TokenKind::Struct);
            register_keyword("enum", TokenKind::Enum);
            register_keyword("return", TokenKind::Return);
            register_keyword("end", TokenKind::End);
            register_keyword("if", TokenKind::If);
            register_keyword("else", TokenKind::Else);
            register_keyword("elseif", TokenKind::Elseif);
            register_keyword("for", TokenKind::For);
            register_keyword("true", TokenKind::Literal, true);
            register_keyword("false", TokenKind::Literal, false);
        }
    }

    std::vector<Token> Tokenizer::tokenize() {
        if (file->content.empty()) {
            return {{
                .token_kind = TokenKind::EndOfFile,
                .source_location = {file->id, 0, 0},
            }};
        }

        current_char = file->content[0]; // Read first char manually instead of next_char() because that would read file->content[1]
        std::vector<Token> tokens;
        while (position <= file->content.size()) {
            const Token token = read_next_token();
            tokens.push_back(token);
            if (token.token_kind == TokenKind::EndOfFile) {
                break;
            }
        }

        KPL_ASSERT_THAT(!tokens.empty(), "Tokenizer must create a token stream with at least an EOF token");
        KPL_ASSERT_THAT(tokens.back().token_kind == TokenKind::EndOfFile);
        return tokens;
    }

    int Tokenizer::peek_next_char(uint32_t lookahead) const {
        KPL_ASSERT_THAT(lookahead > 0);
        if (position + lookahead < file->content.size()) {
            return file->content[position + lookahead];
        } else {
            return EOF;
        }
    }

    void Tokenizer::next_char() {
        if (position < file->content.size() - 1) {
            position++;
            current_char = file->content[position];
        } else {
            position = file->content.size();
            current_char = EOF;
        }
    }

    Token Tokenizer::read_next_token() {
        if (current_char == EOF) {
            return {
                .token_kind = TokenKind::EndOfFile,
                .source_location = {file->id, static_cast<uint32_t>(file->content.size()), 1},
            };
        }

        while (isspace(current_char)) {
            if (current_char == '\n') {
                next_char();
                return {
                    .token_kind = TokenKind::Newline,
                    .source_location = {file->id, position, 1},
                };
            }
            next_char();
        }

        if (isalpha(current_char) || current_char == '_') {
            return read_identifier();
        }
        if (isdigit(current_char)) {
            return read_number_literal();
        }

        switch (current_char) {
            case '#':
                read_comment();
                return read_next_token();
            case '(':
                next_char();
                return {
                    .token_kind = TokenKind::BracketOpen,
                    .source_location = {file->id, position - 1, 1},
                };
            case ')':
                next_char();
                return {
                    .token_kind = TokenKind::BracketClose,
                    .source_location = {file->id, position - 1, 1},
                };
            case '{':
                next_char();
                return {
                    .token_kind = TokenKind::CurlyBracketOpen,
                    .source_location = {file->id, position - 1, 1},
                };
            case '}':
                next_char();
                return {
                    .token_kind = TokenKind::CurlyBracketClose,
                    .source_location = {file->id, position - 1, 1},
                };
            case '.':
                if (peek_next_char() == '.') {
                    if (peek_next_char(2) == '.') {
                        next_char();
                        next_char();
                        next_char();
                        return {
                            .token_kind = TokenKind::Variadic,
                            .source_location = {file->id, position - 3, 3},
                        };
                    }
                } else {
                    next_char();
                    return {
                        .token_kind = TokenKind::Dot,
                        .source_location = {file->id, position - 1, 1},
                    };
                }
            case ',':
                next_char();
                return {
                    .token_kind = TokenKind::Comma,
                    .source_location = {file->id, position - 1, 1},
                };
            case ':':
                next_char();
                if (current_char == ':') {
                    next_char();
                    return {
                        .token_kind = TokenKind::DoubleColon,
                        .source_location = {file->id, position - 2, 2},
                    };
                } else {
                    return {
                        .token_kind = TokenKind::Colon,
                        .source_location = {file->id, position - 1, 1},
                    };
                }
            case '=':
                next_char();
                if (current_char == '=') {
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::Equals,
                    };
                } else {
                    return {
                        .token_kind = TokenKind::Assignment,
                        .source_location = {file->id, position - 1, 1},
                    };
                }
            case '+':
                return read_compound_assignment(BinaryOperatorKind::Plus, CompoundAssignmentKind::PlusEquals);
            case '-':
                return read_compound_assignment(BinaryOperatorKind::Minus, CompoundAssignmentKind::MinusEquals);
            case '*':
                return read_compound_assignment(BinaryOperatorKind::Multiplication, CompoundAssignmentKind::MultiplicationEquals);
            case '/':
                return read_compound_assignment(BinaryOperatorKind::Division, CompoundAssignmentKind::DivisionEquals);
            case '%':
                return read_compound_assignment(BinaryOperatorKind::Modulo, CompoundAssignmentKind::ModuloEquals);
            case '&':
                if (peek_next_char() == '&') {
                    next_char();
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::LogicalAnd,
                    };
                }
            case '|':
                if (peek_next_char() == '|') {
                    next_char();
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::LogicalOr,
                    };
                }
            case '<':
                next_char();
                if (current_char == '=') {
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::LessEquals,
                    };
                } else {
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 1, 1},
                        .data = BinaryOperatorKind::LessThan,
                    };
                }
            case '>':
                next_char();
                if (current_char == '=') {
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::GreaterEquals,
                    };
                } else {
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 1, 1},
                        .data = BinaryOperatorKind::GreaterThan,
                    };
                }
            case '!':
                next_char();
                if (current_char == '=') {
                    next_char();
                    return {
                        .token_kind = TokenKind::Operator,
                        .source_location = {file->id, position - 2, 2},
                        .data = BinaryOperatorKind::NotEquals,
                    };
                } else {
                    return {
                        .token_kind = TokenKind::ExclamationMark,
                        .source_location = {file->id, position - 1, 1},
                    };
                }
            case '"': return read_string_literal();
        }

        std::string unknown_char;
        const uint32_t start_position = position;
        if (is_utf8_character(static_cast<unsigned char>(current_char))) {
            while (is_utf8_character(static_cast<unsigned char>(current_char))) {
                unknown_char += current_char;
                next_char(); // eat unknown utf8 code point
            }
        } else {
            unknown_char += current_char;
            next_char(); // eat unknown char
        }
        diagnostic_sink.report(DiagnosticCode::UnknownCharacter,
            std::format("Unknown character '{}'", unknown_char),
            {
                file->id,
                start_position,
                position - start_position,
            });
        return read_next_token();
    }

    Token Tokenizer::read_identifier() {
        int is_current_char_alpha = isalpha(current_char) || current_char == '_';
        KPL_ASSERT_THAT(is_current_char_alpha, "Tokenizing identifier requires character, received '{}'", static_cast<char>(current_char));
        const uint32_t identifier_start_position = position;
        do {
            next_char();
        } while (isalnum(current_char) || current_char == '_');

        const uint32_t identifier_length = position - identifier_start_position;
        KPL_ASSERT_THAT(identifier_length > 0);
        KPL_ASSERT_THAT(file->content.size() >= identifier_start_position + identifier_length);
        const StringId identifier_id = StringPool::get().store(file->content.substr(identifier_start_position, identifier_length));

        const auto it = keyword_map.find(identifier_id);
        if (it != keyword_map.end()) {
            Token token = it->second;
            token.source_location.file_id = file->id;
            token.source_location.position = identifier_start_position;
            return token;
        }

        return {
            .token_kind = TokenKind::Identifier,
            .source_location = {file->id, identifier_start_position, identifier_length},
            .data = identifier_id,
        };
    }

    Token Tokenizer::read_string_literal() {
        KPL_ASSERT_THAT(current_char == '"', "Tokenizing a string literal requires current_char to be '\"', received '{}'", current_char);
        std::string literal = "";
        next_char(); // eat '"'

        while (current_char != '"') {
            if (current_char == '\\') {
                next_char(); // eat the character to escape

                switch (current_char) {
                    case 'n': literal += '\n'; break;
                    case 't': literal += '\t'; break;
                    case '\\': literal += '\\'; break;
                    case '"': literal += '"'; break;
                    default:
                        diagnostic_sink.report(DiagnosticCode::UnknownEscapeSequence,
                            std::format("Unknown escape sequence '\\{}' in string", current_char),
                            {file->id, position - 1, 2});
                        break;
                }
            } else {
                literal += current_char;
            }
            next_char();
        }

        next_char(); // eat closing '"'

        const uint32_t literal_length = literal.size();
        const StringId literal_id = StringPool::get().store(std::move(literal));
        return {
            .token_kind = TokenKind::Literal,
            .source_location = {file->id, position - literal_length - 2, literal_length + 2}, // -2 and +2 for opening and closing "
            .data = literal_id,
        };
    }

    Token Tokenizer::read_number_literal() {
        KPL_ASSERT_THAT(isdigit(current_char), "Tokenizing numeric literal requires digit, received '{}'", current_char);
        const uint32_t literal_start_position = position;

        // Read the literal data
        NumberLiteralData literal_data;
        if (current_char == '0') {
            const int peeked_char = peek_next_char();
            if (peeked_char == 'b') {
                literal_data = read_binary_number_literal();
            } else if (peeked_char == 'x') {
                literal_data = read_hexadecimal_number_literal();
            } else if (isalpha(peeked_char)) {
                const std::string message = std::format("Unknown number format '0{}', available formats are '0b' (binary) and '0x' (hexadecimal)",
                    (char)peeked_char);
                diagnostic_sink.report(DiagnosticCode::UnknownNumberLiteralFormat, std::move(message), {file->id, position, 2});
                // Eat the literal (don't use any of the reading functions because they could report another diagnostic)
                literal_data.is_malformed_literal = true;
                literal_data.literal = "0";
                while (isalnum(current_char) || current_char == '.' || current_char == '_') {
                    next_char();
                }
            }
        }
        if (literal_data.literal.empty()) {
            literal_data = read_decimal_number_literal();
        }
        KPL_ASSERT_THAT(!literal_data.literal.empty());

        // Check for invalid trailing character
        const uint32_t last_digit_position_plus_one = literal_data.last_digit_position + 1; // +1 because we need to compare the character after the last digit
        if (last_digit_position_plus_one < position && !literal_data.is_malformed_literal) {
            std::string message = "Last character of a ";
            switch (literal_data.format_kind) {
                case IntegerFormatKind::Decimal:
                    message += "decimal literal must be a digit";
                    break;
                case IntegerFormatKind::Binary:
                    message += "binary literal must be '0' or '1'";
                    break;
                case IntegerFormatKind::Hexadecimal:
                    message += "hexadecimal literal must be a digit or a letter from a-f (both lower and upper case letters are allowed)";
                    break;
            }
            diagnostic_sink.report(DiagnosticCode::InvalidTrailingCharacterInLiteral,
                std::move(message),
                {file->id, last_digit_position_plus_one, position - last_digit_position_plus_one});
            literal_data.is_malformed_literal = true;
        }

        if (literal_data.is_malformed_literal) {
            literal_data.literal = "0";
        }

        const uint32_t literal_length = position - literal_start_position;
        if (literal_data.is_float) {
            return {
                .token_kind = TokenKind::Literal,
                .source_location = {file->id, literal_start_position, literal_length},
                .data = std::stod(literal_data.literal.data()),
            };
        } else {
            return {
                .token_kind = TokenKind::Literal,
                .source_location = {file->id, literal_start_position, literal_length},
                .data = IntegerLiteralTokenData{.literal_id = StringPool::get().store(literal_data.literal), .format_kind = literal_data.format_kind},
            };
        }
    }

    NumberLiteralData Tokenizer::read_decimal_number_literal() {
        KPL_ASSERT_THAT(isdigit(current_char), "Tokenizing decimal number literal requires digit, received '{}'", current_char);
        NumberLiteralData literal_data{
            .format_kind = IntegerFormatKind::Decimal,
            .last_digit_position = position,
        };
        while (isalnum(current_char) || current_char == '.' || current_char == '_') {
            if (isdigit(current_char)) {
                literal_data.literal += current_char;
                literal_data.last_digit_position = position;
            } else if (isalpha(current_char) && !literal_data.is_malformed_literal) {
                diagnostic_sink.report(DiagnosticCode::InvalidCharacterInNumberLiteral,
                    "Decimal literal can only contain digits",
                    {file->id, position, 1});
                literal_data.is_malformed_literal = true;
            } else if (current_char == '.') {
                if (literal_data.is_float && !literal_data.is_malformed_literal) {
                    diagnostic_sink.report(DiagnosticCode::MultipleDotsInDecimalLiteral,
                        "Floating point literal can only contain one dot",
                        {file->id, position, 1});
                    literal_data.is_malformed_literal = true;
                } else {
                    literal_data.literal += '.';
                    literal_data.is_float = true;
                }
            }
            next_char(); // eat digit, '.' or '_'
        }
        return literal_data;
    }

    NumberLiteralData Tokenizer::read_binary_number_literal() {
        KPL_ASSERT_THAT(current_char == '0' && peek_next_char() == 'b',
            "Tokenizing binary number literal requires '0b', received '{}{}'",
            current_char,
            peek_next_char());
        next_char(); // eat '0'
        next_char(); // eat 'b'

        NumberLiteralData literal_data{
            .format_kind = IntegerFormatKind::Binary,
            .last_digit_position = position,
        };
        while (isalnum(current_char) || current_char == '.' || current_char == '_') {
            if (current_char == '0' || current_char == '1') {
                literal_data.literal += current_char;
                literal_data.last_digit_position = position;
            } else if (!literal_data.is_malformed_literal) {
                if (isalnum(current_char)) {
                    diagnostic_sink.report(DiagnosticCode::InvalidCharacterInNumberLiteral,
                        "Binary literal can only contain '0' and '1'",
                        {file->id, position, 1});
                    literal_data.is_malformed_literal = true;
                } else if (current_char == '.') {
                    diagnostic_sink.report(DiagnosticCode::InvalidCharacterInNumberLiteral,
                        "Binary literal cannot be a floating point literal",
                        {file->id, position, 1});
                    literal_data.is_malformed_literal = true;
                }
            }
            next_char();
        }
        return literal_data;
    }

    NumberLiteralData Tokenizer::read_hexadecimal_number_literal() {
        KPL_ASSERT_THAT(current_char == '0' && peek_next_char() == 'x',
            "Tokenizing hexadecimal number literal requires '0x', received '{}{}'",
            current_char,
            peek_next_char());
        next_char(); // eat '0'
        next_char(); // eat 'x'

        NumberLiteralData literal_data{
            .format_kind = IntegerFormatKind::Hexadecimal,
            .last_digit_position = position,
        };
        while (isalnum(current_char) || current_char == '.' || current_char == '_') {
            if (isxdigit(current_char)) {
                literal_data.literal += current_char;
                literal_data.last_digit_position = position;
            } else if (!literal_data.is_malformed_literal) {
                if (isalpha(current_char)) {
                    diagnostic_sink.report(DiagnosticCode::InvalidCharacterInNumberLiteral,
                        "Hexadecimal literal can only contain digits and letters a-f (both lower and upper case letters are allowed)",
                        {file->id, position, 1});
                    literal_data.is_malformed_literal = true;
                } else if (current_char == '.') {
                    diagnostic_sink.report(DiagnosticCode::InvalidCharacterInNumberLiteral,
                        "Hexadecimal literal cannot be a floating point literal",
                        {file->id, position, 1});
                    literal_data.is_malformed_literal = true;
                }
            }
            next_char();
        }
        return literal_data;
    }

    Token Tokenizer::read_compound_assignment(BinaryOperatorKind operator_kind, CompoundAssignmentKind assignment_kind) {
        KPL_ASSERT_THAT(current_char == '+' || current_char == '-' || current_char == '*' || current_char == '/' || current_char == '%');
        next_char();
        if (current_char == '=') {
            next_char();
            return {
                .token_kind = TokenKind::CompoundAssignment,
                .source_location = {file->id, position - 2, 2},
                .data = assignment_kind,
            };
        }
        return {
            .token_kind = TokenKind::Operator,
            .source_location = {file->id, position - 1, 1},
            .data = operator_kind,
        };
    }

    void Tokenizer::read_comment() {
        KPL_ASSERT_THAT(current_char == '#', "Reading comment requires '#', received '{}'", current_char);
        next_char(); // eat '#'

        // Two # after each other -> multiline comment
        if (current_char == '#') {
            const uint32_t comment_start_position = position - 1;
            while (!(current_char == '#' && peek_next_char() == '#')) {
                if (peek_next_char() == EOF) {
                    diagnostic_sink.report(DiagnosticCode::MultilineCommentNotClosed,
                        "Multiline comment is not closed. This file may stil compile without issues, but consider closing the comment.",
                        {file->id, comment_start_position, 2});
                    return;
                }

                next_char();
            }

            next_char(); // eat first closing '#'
            next_char(); // eat second closing '#'
        }
        // Single line comment
        else {
            while (current_char != '\n') {
                if (peek_next_char() == EOF) {
                    return;
                }

                next_char();
            }
        }
    }

    void Tokenizer::register_keyword(const std::string& keyword, TokenKind token_kind, TokenData token_data) {
        const StringId keyword_id = StringPool::get().store(keyword);
        keyword_map.emplace(
            keyword_id,
            Token{
                .token_kind = token_kind,
                .source_location = {file->id, 0, static_cast<uint32_t>(keyword.size())},
                .data = token_data,
            });
    }
}
