// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2027 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "utils/string_pool.hpp"

namespace kepler::constants {

    inline const StringId cast_identifier_id = StringPool::get().store("__cast");

}
