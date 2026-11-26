# Changelog

## [0.1.0]

- Initial release: V-HACD 4.1.0 native wrapper (`lge_vhacd`, C ABI version 1) for Linux and Windows x86_64.
- `Vhacd.Decompose`: thread-safe decomposition into `HullData[]` with cancellation support; never throws.
- `VhacdCache`: content-addressed on-disk cache with atomic writes, corruption handling and LRU trimming.
