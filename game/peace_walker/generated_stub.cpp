#include "psprecomp/runtime.hpp"

// Clean-room fallback registration for Metal Gear Solid: Peace Walker
// (ULUS-10509). Replaced at build time when user-generated AOT C++ translation
// units from a legally obtained ULUS-10509 decrypted EBOOT.ELF are linked.
namespace psprecomp {

void register_generated_functions(Runtime & /*runtime*/) {
    // No compiled Peace Walker AOT units linked yet.
}

} // namespace psprecomp

namespace pw {

bool hasCompiledPeaceWalkerCorpus() noexcept {
    return false;
}

} // namespace pw
