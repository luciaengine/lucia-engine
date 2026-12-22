# Security Policy

## Supported versions

Lucia Engine is in pre-release development. Security fixes are applied to the active development branch and shipped in the next weekly release snapshot.

| Version | Supported |
| --- | --- |
| `main` branch | Yes |
| Latest weekly release (`release` branch / `weekly-*` tag) | Yes |
| Older weekly releases | No |

## Reporting a vulnerability

Do not report security vulnerabilities in public GitHub issues or on Discord.

Submit a private report through GitHub Security Advisories:

https://github.com/luciaengine/lucia-engine/security/advisories/new

Include the following details in the report:

- A clear description of the vulnerability and its potential impact.
- Step-by-step reproduction instructions or a minimal proof of concept.
- The affected commit SHA or weekly release tag.
- The platform, architecture, and build configuration (for example `DebugFast` or `Release`).

## Response timeline

- Maintainers aim to acknowledge private reports within 7 days.
- Confirmed issues are triaged, patched on a private branch when appropriate, and disclosed after the fix is merged and published in a release build.
- Reporters are credited in the advisory upon request.

## Scope

In scope:

- The engine runtime, Editor, and Player executables.
- The C# scripting host, compile server transport, and native C ABI boundary.
- Asset importers, parsers, and scene/material deserialization.
- The WebAssembly / WebGPU runtime and Editor build.
- The bundled MCP server and editor debug server.

Out of scope:

- Vulnerabilities inside upstream third-party libraries managed through vcpkg or bundled sources. Report those issues directly to the upstream project. Open a repository issue or advisory if a vcpkg pin bump is needed to pick up an upstream fix.
- Issues that require physical access to the machine or intentionally running untrusted game scripts inside a local project.
