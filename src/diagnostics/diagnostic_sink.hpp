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
#include "diagnostics/source_location.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace kepler {

    class DiagnosticSink {
    public:
        void report(DiagnosticCode code, std::string message);
        void report(DiagnosticCode code, std::string message, SourceLocation source_location);
        void flush();
        uint32_t get_warning_count() const { return warning_count; }
        uint32_t get_error_count() const { return error_count; }

    private:
        uint32_t warning_count = 0;
        uint32_t error_count = 0;
        std::vector<SourceDiagnostic> diagnostics;

        auto find_line_info(const std::vector<LineInfo>& line_infos, uint32_t position) const;
        void update_statistics(DiagnosticCode code);
        void print_statistics() const;
    };

}
