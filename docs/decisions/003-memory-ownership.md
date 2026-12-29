# ADR 003 — Borrow for processing, own for retention

**Status:** Accepted

**Decision.** Use length-delimited borrowed slices for immediate work. An
object that outlives the source buffer must own its data or document an
explicitly longer-lived borrow. Never shallow-copy live owning structs.

**Why.** Copying each field wastes work; keeping pointers into a reader's
reused scratch buffer silently corrupts retained values. A borrowed-key
map would require every caller to maintain immutable, stable key storage.

**Consequences.** A row borrows its bytes. A slice vector owns only its
descriptors. The map copies each distinct key into packed storage and uses
offsets across reallocations. Group accumulators use indices, not pointers
into a changing array. These choices cost storage proportional to distinct
keys but allow input buffers to be reused. Clear, reset, growth and free
have different invalidation rules; document them per type.

**Revisit when** profiling shows a material cost for inputs with guaranteed
stable lifetimes, such as immutable mappings. A borrowed alternative must
make its lifetime explicit, not change the default silently.
