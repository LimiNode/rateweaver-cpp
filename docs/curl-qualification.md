# Bundled curl component advisory pass

Checked 2026-12-14 (UTC). Scope: exact runtime component versions recorded in
curl snapshot `6b3207decfb4a7b04b086ab47eb186e6784edf0c` / `BUILD-MANIFEST.txt`.
Binary provenance, signature, licenses, exact pins and runtime checks are
recorded in the [dependency registry](dependencies.md#pinned-mingw-binary).

Method: fetched each upstream repository's public GitHub security advisories
(REST `repos/<owner>/<repo>/security-advisories?per_page=100`) and exact release
notes; for identified Brotli and zstd CVEs, also inspected the current CVE CNA
record. Raw source responses were retained in the local qualification artifacts; the
links below identify public upstream sources.
An empty upstream advisory list only means that channel returned no public
advisories. It does not establish that the component is vulnerability-free or
that every disclosure channel was searched. This bounded pass is not an SBOM
scanner, source audit, exploitability assessment or reproducible-build check.

| Component | Packaged version | Sources checked | Observed findings / applicability |
| --- | --- | --- | --- |
| LibreSSL | 4.4.1 | [upstream advisories](https://github.com/libressl/portable/security/advisories), [4.4.1 notes](https://ftp.openbsd.org/pub/OpenBSD/LibreSSL/libressl-4.4.1-relnotes.txt), [release](https://github.com/libressl/portable/releases/tag/v4.4.1) | Advisory API returned 0. Release explicitly fixes an out-of-bounds read during TLS 1.2 renegotiation and interoperability with peers sending >32 signature algorithms. Packaged version contains that stated fix. Full current vulnerability applicability remains unknown beyond these sources. |
| libssh2 | 1.11.1 | [advisories](https://github.com/libssh2/libssh2/security/advisories), [1.11.1 release](https://github.com/libssh2/libssh2/releases/tag/libssh2-1.11.1) | Advisory API returned 0. Release notes include strict KEX fixing CVE-2023-48795 (Terrapin). The linked standalone `https://libssh2.org/security.html` returned HTTP 404 in this pass; that channel could not be assessed. No complete current applicability conclusion. |
| nghttp2 | 1.71.0 | [advisories](https://github.com/nghttp2/nghttp2/security/advisories), [1.71.0 release](https://github.com/nghttp2/nghttp2/releases/tag/v1.71.0) | 5 published advisories returned. Stated affected ranges exclude 1.71.0: CVE-2026-27135 <=1.68.0 (patched 1.68.1), CVE-2024-28182 <1.61.0, CVE-2023-35945 <1.55.0, CVE-2023-44487 <1.57.0, CVE-2020-11080 <1.41.0. Release also records signed integer/window and size_t overflow fixes. |
| nghttp3 | 1.19.0 | [advisories](https://github.com/ngtcp2/nghttp3/security/advisories), [1.19.0 release](https://github.com/ngtcp2/nghttp3/releases/tag/v1.19.0) | Advisory API returned 0. Release lists ASAN/fuzz, priority buffer-limit and allocation-alignment changes without CVE identifiers. Those changes are included at this version; absence of advisories leaves broader applicability unknown. |
| ngtcp2 | 1.26.0 | [advisories](https://github.com/ngtcp2/ngtcp2/security/advisories), [1.26.0 release](https://github.com/ngtcp2/ngtcp2/releases/tag/v1.26.0) | 2 advisories returned. CVE-2026-40170 affects <=1.22.0 (patched 1.22.1); CVE-2024-52811 lists v1.9.0 (patched 1.9.1). packaged 1.26.0 is outside those stated affected ranges. |
| Brotli | 1.2.1 | [advisories](https://github.com/google/brotli/security/advisories), [1.2.1 release](https://github.com/google/brotli/releases/tag/v1.2.1), [CVE-2026-111497 CNA record](https://cveawg.mitre.org/api/cve/CVE-2026-111497) | Advisory API returned 0, but release explicitly identifies CVE-2026-111497 decoder out-of-bounds write/RCE. CNA affected intervals are 1.0.3..<1.0.10,1.1.0..<1.1.1 and 1.2.0..<1.2.1; CNA recommends 1.2.1. Thus packaged 1.2.1 is the stated fixed version, not an affected version for this CVE. |
| zlib-ng | 2.3.3 | [advisories](https://github.com/zlib-ng/zlib-ng/security/advisories), [2.3.3 release](https://github.com/zlib-ng/zlib-ng/releases/tag/2.3.3) | Advisory API returned 0. Release notes include a minigzip gz_compress_mmap integer-overflow fix. No identified CVE or current vulnerable range from these checked sources; applicability outside this evidence remains unknown. curl reports its zlib compatibility version as 1.3.1.zlib-ng; build manifest pins actual zlib-ng 2.3.3. |
| zstd | 1.6.0 | [advisories](https://github.com/facebook/zstd/security/advisories), [1.6.0 release](https://github.com/meta/zstd/releases/tag/v1.6.0), [CVE-2026-124851 CNA record](https://cveawg.mitre.org/api/cve/CVE-2026-124851) | Advisory API returned 0, but release explicitly identifies CVE-2026-124851 and fixes streaming decompression disclosure of uninitialized memory. CNA affected range is 1.5.1..1.5.7 inclusive; packaged 1.6.0 is outside it. Release also includes multiple memory-safety fixes; no claim that every optional feature has been separately assessed. |
| libpsl | 0.23.3 | [advisories](https://github.com/rockdaboot/libpsl/security/advisories), [0.23.3 release](https://github.com/rockdaboot/libpsl/releases/tag/0.23.3) | Advisory API returned 0. Exact release lists a Meson cross-build fix, without security claims or vulnerable ranges. Broader current applicability remains unknown. Public suffix data manifest entry is 2026-12-08, commit d5115742d9ef78a8a001a1b6f8b3daca82a58ed1. |

## Interpretation

No checked advisory's explicit affected range included the packaged version.
Several bundled versions are security-fix releases, especially Brotli 1.2.1,
zstd 1.6.0 and LibreSSL 4.4.1. Empty advisory feeds are not sufficient evidence
for a blanket clean result; non-GitHub disclosures and undisclosed defects are
outside the established evidence. Recheck advisories before production rollout.

