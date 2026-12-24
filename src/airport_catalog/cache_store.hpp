/* CDDL-1.0; see the project's COPYING. */
#ifndef BP_AIRPORT_CACHE_STORE_HPP
#define BP_AIRPORT_CACHE_STORE_HPP

#include "catalog_types.hpp"
#include <memory>

namespace bpapt {

typedef bool (*Authorize)(void *user);

// In-process transaction. Prepare acquires a nonblocking writer lock,
// validates/reuses the prior file and creates a private candidate on MISS.
// Publish revalidates the input plan on MISS, then calls the mandatory
// authorization callback immediately before publication (including HIT).
// Destruction releases the writer lock.
// Destruction without publication also drops the candidate.
class CacheTransaction {
public:
    virtual ~CacheTransaction() {}
    virtual const QueryImage &image() const = 0;
    virtual QueryImage take_image() = 0;
    virtual uint64_t key() const = 0;
    virtual uint64_t persistent_digest() const = 0;
    virtual const std::string &identity() const = 0;
    virtual bool hit() const = 0;
    virtual bool publish(Authorize authorize, void *user, std::string &error) = 0;
};

typedef void (*Progress)(const char *message, void *user);
std::unique_ptr<CacheTransaction> prepare_cache(const std::string &root,
    bool force, Progress progress, void *user, std::string &error);

} // namespace bpapt
#endif
