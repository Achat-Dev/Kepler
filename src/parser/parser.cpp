// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2025 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "parser/parser.hpp"
#include "ast/abstract_syntax_tree.hpp"
#include "ast/ast_node.hpp"
#include "ast/enum.hpp"
#include "ast/extern.hpp"
#include "ast/statements/import_statement.hpp"
#include "ast/statements/module_statement.hpp"
#include "ast/struct.hpp"
#include "diagnostics/diagnostic.hpp"
#include "diagnostics/source_location.hpp"
#include "lexer/token.hpp"
#include "utils/arena_allocator.hpp"
#include "utils/assert.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <utility>
#include <vector>

namespace kepler {

    AbstractSyntaxTree Parser::parse() {
        KPL_ASSERT_THAT(!tokens.empty());
        KPL_ASSERT_THAT(tokens.back().token_kind == TokenKind::EndOfFile, "Final token should be EOF, received '{}'", tokens.back().token_kind);

        AbstractSyntaxTree ast{.allocator = ArenaAllocator(kibibyte_size * 16, file->path.filename().string())};
        allocator = &ast.allocator;
        while (current_token->token_kind != TokenKind::EndOfFile) {
            switch (current_token->token_kind) {
                case TokenKind::Module: {
                    ModuleStatement* ast_node = parse_module();
                    if (ast_node) {
                        if (ast.module_statement != nullptr) {
                            diagnostic_sink.report(DiagnosticCode::ModuleRedefinition,
                                "'module' can only be specified once per file",
                                ast_node->source_location);
                            break;
                        }

                        ast.module_statement = ast_node;
                    }
                    break;
                }
                case TokenKind::Import: {
                    ImportStatement* ast_node = parse_import();
                    if (ast_node) {
                        ast.import_statements.push_back(ast_node);
                    }
                    break;
                }
                case TokenKind::Export: {
                    ExportableNode* ast_node = parse_export();
                    if (ast_node) {
                        switch (ast_node->node_kind) {
                            case ASTNodeKind::Struct:
                            case ASTNodeKind::Enum:
                                ast.type_nodes.push_back(static_cast<TypeNode*>(ast_node));
                                break;
                            default:
                                ast.top_level_nodes.push_back(ast_node);
                                break;
                        }
                    }
                    break;
                }
                case TokenKind::Extern: {
                    SourceLocation linkage_source_location = current_token->source_location;
                    linkage_source_location.size = 1;
                    Extern* ast_node = parse_extern(LinkageKind::Extern, std::move(linkage_source_location));
                    if (ast_node) {
                        ast.top_level_nodes.push_back(ast_node);
                    }
                    break;
                }
                case TokenKind::Struct: {
                    SourceLocation linkage_source_location = current_token->source_location;
                    linkage_source_location.size = 1;
                    Struct* ast_node = parse_struct(LinkageKind::Intern, std::move(linkage_source_location));
                    if (ast_node) {
                        ast.type_nodes.push_back(ast_node);
                    }
                    break;
                }
                case TokenKind::Enum: {
                    SourceLocation linkage_source_location = current_token->source_location;
                    linkage_source_location.size = 1;
                    Enum* ast_node = parse_enum(LinkageKind::Intern, std::move(linkage_source_location));
                    if (ast_node) {
                        ast.type_nodes.push_back(ast_node);
                    }
                    break;
                }
                case TokenKind::Identifier: {
                    SourceLocation linkage_source_location = current_token->source_location;
                    linkage_source_location.size = 1;
                    ExportableNode* ast_node = parse_top_level_identifier(LinkageKind::Intern, std::move(linkage_source_location));
                    if (ast_node) {
                        ast.top_level_nodes.push_back(ast_node);
                    }
                    break;
                }
                case TokenKind::Newline:
                    next_token(true);
                    break;
                default:
                    diagnostic_sink.report(DiagnosticCode::UnexpectedToken,
                        std::format("Unexpected token '{}' on top level, expected '{}', '{}', '{}', '{}', '{}' or function definition",
                            current_token->token_kind,
                            TokenKind::Module,
                            TokenKind::Import,
                            TokenKind::Struct,
                            TokenKind::Export,
                            TokenKind::Extern),
                        current_token->source_location);
                    recover(SynchronizationSet<TokenKind::Newline>{}, SynchronizationSet<TokenKind::Newline>{});
                    break;
            }
        }

        if (ast.module_statement == nullptr) {
            const StringId fallback_identifier_id = StringPool::get().store("__file_" + file->path.filename().string());
            // clang-format off
            ast.module_statement = ast.allocator.allocate<ModuleStatement>(IdentifierPath{
                    .identifier_parts = {{.identifier_id = fallback_identifier_id, .source_location = {}}}
                },
                SourceLocation{});
            // clang-format on
        }

        allocator = nullptr;
        return ast;
    }

    int Parser::get_operator_precedence(BinaryOperatorKind operator_kind) const {
        switch (operator_kind) {
            case BinaryOperatorKind::LogicalOr:
                return 100;

            case BinaryOperatorKind::LogicalAnd:
                return 110;

            case BinaryOperatorKind::LessThan:
            case BinaryOperatorKind::GreaterThan:
            case BinaryOperatorKind::Equals:
            case BinaryOperatorKind::NotEquals:
            case BinaryOperatorKind::LessEquals:
            case BinaryOperatorKind::GreaterEquals:
                return 200;

            case BinaryOperatorKind::Plus:
            case BinaryOperatorKind::Minus:
                return 210;

            case BinaryOperatorKind::Multiplication:
            case BinaryOperatorKind::Division:
            case BinaryOperatorKind::Modulo:
                return 220;
        }
        KPL_ASSERT_UNREACHABLE("Missing operator precedence implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }

    void Parser::next_token(bool skip_newline) {
        if (current_token_index < tokens.size() - 1) {
            current_token_index++;
            current_token = &tokens[current_token_index];

            if (current_token->token_kind == TokenKind::Newline && skip_newline) {
                next_token(skip_newline);
            }
        }
    }

    void Parser::previous_token(bool skip_newline) {
        if (current_token_index > 0) {
            current_token_index--;
            current_token = &tokens[current_token_index];

            if (current_token->token_kind == TokenKind::Newline && skip_newline) {
                previous_token(skip_newline);
            }
        }
    }

    TokenKind Parser::peek_next_token_kind(size_t lookahead, bool skip_newline) const {
        KPL_ASSERT_THAT(lookahead > 0);
        TokenKind result = TokenKind::EndOfFile;
        size_t i = 1;
        while (i <= lookahead) {
            if (current_token_index + i >= tokens.size()) {
                return TokenKind::EndOfFile;
            }

            result = tokens[current_token_index + i].token_kind;
            if (result == TokenKind::Newline && skip_newline) {
                lookahead++;
            }
            i++;
        }
        return result;
    }

    void Parser::jump_to_token(size_t index) {
        KPL_ASSERT_THAT(index < tokens.size());
        current_token_index = index;
        current_token = &tokens[current_token_index];
    }

    // TODO (improvement): Maybe don't allow newlines between submodule identifiers
    std::expected<IdentifierPath, Diagnostic> Parser::parse_identifier_path(TokenKind delimiter_token, IdentifierPathParseKind path_parse_kind) {
        KPL_ASSERT_THAT(current_token->token_kind == TokenKind::Identifier);
        KPL_ASSERT_THAT(std::holds_alternative<StringId>(current_token->data));
        const uint32_t source_location_start_position = current_token->source_location.position;
        std::vector<IdentifierPathPart> identifier_parts{
            {std::get<StringId>(current_token->data), current_token->source_location},
        };
        next_token(true); // eat identifier
        while (current_token->token_kind == delimiter_token) {
            next_token(true); // eat delimiter
            if (current_token->token_kind != TokenKind::Identifier) {
                const SourceLocation& unexpected_token_source_location = current_token->source_location;
                previous_token(true); // jump back to delimiter because otherwise the next line will be skipped because of the recovery
                return std::unexpected(Diagnostic{
                    .code = DiagnosticCode::UnexpectedToken,
                    .message = std::format("Expected identifier after '{}'", delimiter_token),
                });
            }
            KPL_ASSERT_THAT(std::holds_alternative<StringId>(current_token->data));
            identifier_parts.push_back({
                .identifier_id = std::get<StringId>(current_token->data),
                .source_location = current_token->source_location,
            });
            next_token(true); // eat identifier
        }

        previous_token(true); // Go back to last identifier to create source location
        SourceLocation path_source_location{
            .file_id = file->id,
            .position = source_location_start_position,
            .size = (current_token->source_location.position + current_token->source_location.size) - source_location_start_position,
        };

        switch (path_parse_kind) {
            case IdentifierPathParseKind::IncludeLastIdentifier:
                next_token(true); // eat last identifier
                break;
            case IdentifierPathParseKind::ReturnAtLastIdentifier:
                identifier_parts.pop_back();
                previous_token(true); // Go back to last delimiter
                previous_token(true); // Go back to last actual identifier
                path_source_location.size = (current_token->source_location.position + current_token->source_location.size) - source_location_start_position;
                next_token(true); // eat last actual identifier
                next_token(true); // eat last delimiter
                break;
            default:
                KPL_ASSERT_UNREACHABLE("Missing identifier path parse implementation for parse kind '{}'", static_cast<int>(path_parse_kind));
        }
        return IdentifierPath{
            .identifier_parts = std::move(identifier_parts),
            .separator_id = StringPool::get().store(std::format("{}", delimiter_token)),
            .source_location = std::move(path_source_location),
        };
    }

    std::expected<TypeIdentifier, Diagnostic> Parser::parse_type_identifier() {
        KPL_ASSERT_NOT_NULLPTR(current_token);
        KPL_ASSERT_THAT(current_token->token_kind == TokenKind::Identifier);
        TypeIdentifier type_identifier{.module_path = std::nullopt};
        if (peek_next_token_kind(1, true) == TokenKind::DoubleColon) {
            const auto type_module_path = parse_identifier_path(TokenKind::DoubleColon, IdentifierPathParseKind::ReturnAtLastIdentifier);
            if (!type_module_path.has_value()) {
                return std::unexpected(type_module_path.error());
            }
            type_identifier.module_path = std::move(type_module_path.value());
        }
        KPL_ASSERT_THAT(current_token->token_kind == TokenKind::Identifier);
        KPL_ASSERT_THAT(std::holds_alternative<StringId>(current_token->data));
        type_identifier.identifier_id = std::get<StringId>(current_token->data);
        type_identifier.source_location = current_token->source_location;
        next_token(true); // eat type identifier
        return type_identifier;
    }

    IdentifierPath Parser::identifier_id_to_path(StringId identifier_id, SourceLocation source_location) const {
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        return {
            .identifier_parts = {{
                .identifier_id = identifier_id,
                .source_location = source_location,
            }},
            .source_location = source_location,
        };
    }

}
