// SPDX-License-Identifier: MIT
#pragma once
#include "pool.hpp"

namespace db {
void resizeMapping(Pool&,const Geometry&,Attribute&,U64 bytes,U64 initialized,bool forMft=false);
Bytes emptyTree(const Inspector&);
Record releaseObjectId(const Inspector&,Stage&,Pool&,const Record&);
void writeObjectTree(const Inspector&,Stage&,Pool&,Record&,const std::vector<Entry>&);
void writeTree(const Inspector&,Stage&,Pool&,Record&,const std::vector<Entry>&);
} // namespace db
