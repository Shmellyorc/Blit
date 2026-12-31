# Blit website

Run the following from the repository root with Python 3.12. The static build needs the public references, examples, editor grammar and native source tables in this checkout. Serve the output from the root of an HTTP origin.

## Develop and preview

```sh
python3 -m venv website/.venv
website/.venv/bin/python -m pip install -r website/requirements.txt
website/.venv/bin/python website/build.py
website/.venv/bin/python website/validate.py
website/.venv/bin/python -m http.server 4173 --bind 127.0.0.1 --directory website/dist
```

Open [the preview](http://127.0.0.1:4173/). Rerun the build after edits. An ordinary local build uses the recorded public release response. Add `--refresh` to fetch fresh metadata and verify published asset links. Only `website/dist` goes on the web server.

The shared templates, palette and behavior live in `ui.py` and `assets/`. The chapter generator reads the public Markdown and supplements it with installation, diagnostics, call forms and sample links. The highlighter reads the Blit TextMate patterns in `editors/vscode/syntaxes` and uses the SDK catalog to link functions. The local dark theme uses lavender for control words, cyan for numbers, orange for strings and blue for calls. It uses lexical information, so editor-only semantic scopes and a user's custom theme can differ.

## Qualify changes

Generate the SDK with the Unix Makefiles generator, localization enabled and CMake link scripts present. The registry extractor reuses the existing Blit executable link line on Linux. Rebuild the SDK before checking for catalog drift.

```sh
cmake -S . -B build-release -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DBLIT_ENABLE_LOCALE=ON
cmake --build build-release
website/.venv/bin/python website/catalog.py build-release
website/.venv/bin/python website/test_snippets.py build-release/blit
website/.venv/bin/python website/test_programs.py build-release/blit
website/.venv/bin/python tests/network_relay.py build-release/blit .
```

For full window lifecycle tests, run `test_programs.py` with `--xvfb` inside an isolated Xvfb session with xdotool, SDL’s x11 driver and a Vulkan device. The default run uses SDL offscreen and skips window-interaction checks. Run the native headless relay test separately to check the gameplay protocol. The Steam example handles missing services. Testing real lobbies requires an authorized Steam environment.

Keep a short, unique search description for each Docs chapter in `content/descriptions.json`. Use the exact chapter title as the key.

The Docs walkthroughs live under `content/guides/`. Use a Markdown heading `## Chapter` or `## Chapter / Subsection` matching the reference, then `### Task`, a short explanation and a fenced example. The build rejects unknown headings. Validation requires at least three blocks per teaching page and keeps code visible when long notes collapse.

To run the rendered Docs listings, use a Linux machine with Xvfb, xdotool, the SDL X11 driver and Vulkan. Use the private PulseAudio null sink below for playback examples. The runner creates temporary projects, starts local servers on loopback ports 8000 and 8765, and checks the syntax of shell, JSON and Python listings. Install the WebSocket dependency in the test environment only. Use `--match types-and-numbers` to run one topic.

```sh
website/.venv/bin/python -m pip install websockets==15.0.1
SDL_VIDEO_DRIVER=x11 bash tools/ci/with_test_audio.sh xvfb-run -a website/.venv/bin/python website/test_guides.py build-release/blit
```

The browser test starts its own temporary server. Set `CHROMIUM` to a local executable or install Playwright's Chromium. Set `AXE` to a local copy of axe-core’s `axe.min.js` to enable the accessibility pass. Set `CAPTURES` outside the public tree to retain screenshots.

```sh
website/.venv/bin/python -m pip install playwright==1.66.0
website/.venv/bin/python -m playwright install chromium
website/.venv/bin/python website/browser_test.py
```

The pull-request workflow checks the offline production files. Run the native checks when changing the SDK or examples. Review real page captures, focus order and content in addition to automated tests. After changing art or typography, run `website/previews.py` using the same Python environment with the preview server on port 4173, review the social cards, then rebuild.

## Browser games in the development preview

Publish a Showcase example as `web-wasm32` with the installed matching SDK. Keep the resulting
package outside the source checkout. Place each package in a directory named after the example's
URL slug, such as `mine-main` for Switchback Mine. Include its HTML launcher, player, game data and
licenses. Build the preview with `python website/build.py --browser-games /path/to/packages` and run
`website/validate.py` as usual. Click Play in the hosted game before sharing the preview. The regular
website build uses the same Showcase without browser play links.

## Content updates

Use `delta : number` for frame and fixed-update callbacks in published examples.
Put enum members and named dictionary fields on separate lines, even for a
single member or field. Run the matching SDK's formatter on changed examples.

- For new or changed public symbols, regenerate with `website/.venv/bin/python website/catalog.py build-release --write`. Review the TSV and input fingerprint. Keep the public library behavior tables current and supply missing descriptions in `content/notes.txt` and enum group usage in `content/enum-notes.txt`. Check defaults, platform availability, required imports, ownership transfer, errors and overloads against the implementation. The inventory check catches missing slots and signature drift. It cannot verify all prose.
- Add diagnostics to the public compiler table and the cause and repair inventory in `manual.py`. Extend the compiler checks for executable examples.
- Write a short introduction and a practical tip for each current Guides chapter in `content/lessons.md`. Match the source heading exactly. Include cleanup advice when a chapter creates resources.
- Give each library module a short directory summary in `content/modules.txt` and a practical introduction in `content/module-guides.md`. Point the module at a tested chapter listing or use `content/quick.md` for a standalone example. Add plain text hints in `content/parameters.txt`. Use a parameter name for a shared explanation, `module.parameter` for a narrower one or `module.function.parameter` for an exception. The compiler catalog still supplies every signature.
- Render `road.bl` and `grove.bl` from `content/` in a scratch directory. Keep `grove.ldtk` beside the script. Verify the exported frames against `assets/road.webp` and `assets/signal.webp`. The Signal Ridge platformer has its own capture in `assets/signal-ridge.webp`.
- Add runnable projects and explicit file lists to `examples.py`. Keep sample assets in the source archive. Use captures from the corresponding program. Only verified examples with images belong in the showcase.
- Record approved partners in `content/partners.json` with `name`, `url` and `role`. Require owner approval of the description and link. Keep an empty array when none are announced.
- Keep new links stable. If a chapter moves, add a permanent path redirect in `website/_redirects` and test it with Wrangler. The version selector and search indexes use the CMake project version.
- The fonts are Source Serif 4 from the Fontsource variable package (5.3.2). The symbol sheet uses Lucide Static 0.468.0. Retain the license texts in `assets/`. The illustrated plates and hilltop image are project artwork. The demo frame shows that artwork loaded by `content/first-blit/main.bl`. Keep it separate from game captures.

## Cloudflare Workers Builds

Connect the GitHub repository to [Workers Builds](https://developers.cloudflare.com/workers/ci-cd/builds/configuration/). The root [Wrangler configuration](../wrangler.jsonc) publishes only `website/dist`. There is no server entry point, asset binding, database or paid add-on. Python generates the site during the build. Wrangler handles the upload. No Pages project or additional GitHub deployment workflow is needed.

### Dashboard settings

Under **Workers & Pages → blit-website → Settings → Build**, use these settings for GitHub builds.

| Setting | Value |
| --- | --- |
| Repository | `Shmellyorc/Blit` |
| Worker name | `blit-website` |
| Root directory | `/` (repository root) |
| Build command | `python3 -m pip install -r website/requirements.txt && python3 website/build.py --refresh && python3 website/validate.py` |
| Deploy command | `npx --yes wrangler@4.173.1 deploy` |
| Preview command | `npx --yes wrangler@4.173.1 preview` |
| Production branch | `main` |
| Enable Preview Builds | On |
| Build variables | `PYTHON_VERSION=3.12.14`, `NODE_VERSION=24.24.0`, `SKIP_DEPENDENCY_INSTALL=1` |
| Runtime variables and secrets | None |

Apply the [build variables](https://developers.cloudflare.com/workers/ci-cd/builds/build-image/) to both production and preview builds. The command installs the pinned Python dependencies and invokes a pinned Wrangler version through npx. Leave Python assertions enabled. Use Cloudflare's automatically generated build token. The release check uses public GitHub data. Keep credentials out of the repository and build output.

### Review and automatic deployments

Keep production on `main`. During initial review, only `website/initial` contains the website. If the Git import requires an immediate production deployment, defer that step until the website has been reviewed and merged. Never select the review branch as production. Leave DNS and custom domains unchanged during review.

For a first hosted [Preview](https://developers.cloudflare.com/workers/previews/get-started/) before production exists, check out the review branch, verify its commit, run the build command above, authenticate with `npx --yes wrangler@4.173.1 login` and run the **Preview command**. Preview URLs are public by default. Check the commit and the `X-Robots-Tag: noindex` header on the generated `workers.dev` URL. The canonical host should remain `https://blit-lang.com`.

Once connected, check [Branch control](https://developers.cloudflare.com/workers/ci-cd/builds/build-branches/). Pushes to other branches run the build and Preview commands. Pushes to `main` run the build and deploy commands. Review Home, Why Blit, Docs, Stdlib, Examples and Downloads on desktop and mobile before merging. Check artwork at rest, search, navigation, copy, version switching and a source ZIP.

### Test static routing locally

After building, run these from the repository root. Restart the local server after rebuilding because the generator replaces the output directory.

```sh
npx --yes wrangler@4.173.1 deploy --dry-run
npx --yes wrangler@4.173.1 dev --local --ip 127.0.0.1 --port 8787
```

In a second terminal, check the redirect to `/docs/?from=test`, the security headers and one-day cache on the stylesheet, and a real 404 with the custom error page.

```sh
curl -sSI 'http://127.0.0.1:8787/docs?from=test'
curl -sSI http://127.0.0.1:8787/assets/style.css
curl -si http://127.0.0.1:8787/docs/missing-page-check/
```

Wrangler uses directory indexes for clean URLs and `404.html` for missing paths. The build copies [header rules](_headers) into the asset directory for [Cloudflare](https://developers.cloudflare.com/workers/static-assets/headers/). HTML revalidates on each request. The generator also copies `website/_redirects` when present for [path redirects](https://developers.cloudflare.com/workers/static-assets/redirects/). Keep host redirects separate.

### Release metadata and archived manuals

The edition normally follows the latest published release or uses `next` for
development documentation. Set `QUALIFIED_VERSION` in `ui.py` to enable the
numbered manual before publication. The download cards
still use the verified public release cache. The build redirects former
`/docs/next/` and `/stdlib/next/` links to the numbered edition while there is
no separate development edition.

Publish a stable GitHub release from a tag matching the CMake version. Keep the matching website sources on `main` when publishing. The qualification workflow accepts the planned `release_tag` before tagging and uses the SDK tag for tagged builds. Release builds use that tag in generated `blit.project` schema URLs. For a local release build, configure CMake with `-DBLIT_RELEASE_BUILD=ON` and `-DBLIT_RELEASE_TAG` set to the matching tag. Run `blit new` and `blit init` in scratch projects and check the generated `$schema` field, JSON validation, editor suggestions and the bundled extension schema. After tagging, verify that the remote URL returns the exact schema from the tag. Existing manifests retain their original references. Stage the tested `blit-<platform>-<architecture>-sdk.tar.gz` files, `INSTALL.md`, `SHA256SUMS` and any extension update in the draft before publishing. Generate the manifest with `sha256sum` over every other file. Give each release note section a Markdown level-two heading and use one bullet per line.

The [release workflow](../.github/workflows/release-website.yml) checks out the trusted main branch, reads GitHub's published release list and latest stable tag, verifies asset URLs, sizes and hashes against the manifest and validates the generated site. It updates the offline release cache and freezes the matching manual and search data once in `website/editions/`. On later releases the build restores archived manuals under their original URLs with versioned search and a noindex directive. Keep the public assets referenced by older manuals available.

The workflow pushes only generated release data and manuals to `main` with the job's temporary repository token. That push starts the existing Workers Builds production deployment. Preserve permission to push these files and include them in any Cloudflare watch paths. No deploy hook or stored Cloudflare credential is required. Production builds fetch GitHub metadata again. A failed verification stops deployment. After correcting a failed release update, rerun **Refresh Blit downloads** on `main`.

## Domains and verification

1. After approval, add `blit-lang.com` as a custom domain under **Settings → Domains & Routes** for the production Worker and verify HTTPS. Use `blit-lang.com` as the canonical host.
2. Enable proxied DNS and active TLS for `blit-lang.org`. Import [cloudflare-redirects.csv](cloudflare-redirects.csv) into a [Cloudflare Bulk Redirect list](https://developers.cloudflare.com/rules/url-forwarding/bulk-redirects/reference/csv-file-format/), then enable a rule for that list. The 301 rule matches the alternate host over HTTP or HTTPS and preserves paths and query strings. It leaves subdomains alone. Enable HTTPS for the primary domain. The CSV stays outside the public site.
3. Check the homepage, deep documentation URLs, static assets, a missing page returning HTTP 404, the 301 destination, response headers and GitHub downloads on the deployed origin. `_headers` provides cache and security directives for static responses.
4. Verify the primary domain separately in Google Search Console and Bing Webmaster Tools using owner-supplied DNS records. Submit `https://blit-lang.com/sitemap.xml` to each. Confirm the selected canonical host after indexing.
5. Validate live structured data and inspect real-user Web Vitals after traffic is available. Local timings do not measure visitor network conditions.

Test the public hosts after activation. The first request should return a 301 with the same path and query on the primary host. The next two should return 200 and the final request should return 404.

```sh
curl -sSI 'https://blit-lang.org/docs/?from=preview'
curl -sSI https://blit-lang.com/robots.txt
curl -sSI https://blit-lang.com/sitemap.xml
curl -sSI https://blit-lang.com/missing-page-check/
```
