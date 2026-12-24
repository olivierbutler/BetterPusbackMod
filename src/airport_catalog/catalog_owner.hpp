/* CDDL-1.0; see the project's COPYING. */
#ifndef BP_AIRPORT_CATALOG_OWNER_HPP
#define BP_AIRPORT_CATALOG_OWNER_HPP

#include "catalog_types.hpp"
#include <memory>
#include <utility>

namespace bpapt {
enum class AdoptResult { More, Ready, Failed };
class CatalogAdopter {
public:
    explicit CatalogAdopter(QueryImage &&);
    ~CatalogAdopter();
    AdoptResult step(size_t max_records, std::string &error);
    bp_airport_catalog_t *release();
private:
    struct State;
    std::unique_ptr<State> state_;
};

// Validates and takes ownership of an already decoded image.
// Called only for a complete prepared result. No filesystem access.
bp_airport_catalog_t *adopt_image(QueryImage &&image, std::string &error);
}
#endif
