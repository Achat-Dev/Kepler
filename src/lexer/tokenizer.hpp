// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2025 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "diagnostics/diagnostic_sink.hpp"
#include "io/file.hpp"
#include "lexer/integer_format_kind.hpp"
#include "lexer/operator_kind.hpp"
#include "lexer/token.hpp"
#include "utils/string_pool.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace kepler {

    struct NumberLiteralData {
        std::string literal = "";
        IntegerFormatKind format_kind = IntegerFormatKind::Decimal;
        uint32_t last_digit_position = 0;
        bool is_malformed_literal = false;
        bool is_float = false;
    };

    class Tokenizer {
    public:
        Tokenizer(const File* file, DiagnosticSink& diagnostic_sink);
        std::vector<Token> tokenize();

    private:
        const File* file;
        DiagnosticSink& diagnostic_sink;
        int current_char = ' ';
        uint32_t position = 0;

        int peek_next_char(uint32_t lookahead = 1) const;
        void next_char();
        Token read_next_token();
        Token read_identifier();
        Token read_string_literal();
        Token read_number_literal();
        NumberLiteralData read_decimal_number_literal();
        NumberLiteralData read_binary_number_literal();
        NumberLiteralData read_hexadecimal_number_literal();
        Token read_compound_assignment(BinaryOperatorKind operator_kind, CompoundAssignmentKind assignment_kind);
        void read_comment();
        void register_keyword(const std::string& keyword, TokenKind token_kind, TokenData token_data = std::monostate{});

        static std::unordered_map<StringId, Token> keyword_map;
    };

}
