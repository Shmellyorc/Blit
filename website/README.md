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

To run the rendered Docs listings, use a Linux machine with Xvfb, xdotool, the SDL X11 driver and Vulkan. The runner creates temporary projects, uses dummy audio, starts local servers on loopback ports 8000 and 8765, and checks the syntax of shell, JSON and Python listings. Install the WebSocket dependency in the test environment only. Use `--match types-and-numbers` to run one topic.

```sh
website/.venv/bin/python -m pip install websockets==15.0.1
SDL_VIDEO_DRIVER=x11 xvfb-run -a website/.venv/bin/python website/test_guides.py build-release/blit
```

The browser test starts its own temporary server. Set `CHROMIUM` to a local executable or install Playwright's Chromium. Set `AXE` to a local copy of axe-core’s `axe.min.js` to enable the accessibility pass. Set `CAPTURES` outside the public tree to retain screenshots.

```sh
website/.venv/bin/python -m pip install playwright==1.66.0
website/.venv/bin/python -m playwright install chromium
website/.venv/bin/python website/browser_test.py
```

The pull-request workflow checks the offline production files. Run the native checks when changing the SDK or examples. Review real page captures, focus order and content in addition to automated tests. After changing art or typography, run `website/previews.py` using the same Python environment with the preview server on port 4173, review the social cards, then rebuild.

## Content updates

- For new or changed public symbols, regenerate with `website/.venv/bin/python website/catalog.py build-release --write`. Review the TSV and input fingerprint. Keep the public library behavior tables current and supply missing descriptions in `content/notes.txt` and enum group usage in `content/enum-notes.txt`. Check defaults, platform availability, required imports, ownership transfer, errors and overloads against the implementation. The inventory check catches missing slots and signature drift. It cannot verify all prose.
- Add diagnostics to the public compiler table and the cause and repair inventory in `manual.py`. Extend the compiler checks for executable examples.
- Add runnable projects and explicit file lists to `examples.py`. Keep sample assets in the source archive. Use captures from the corresponding program. Only verified examples with images belong in the showcase.
- Record approved partners in `content/partners.json` with `name`, `url` and `role`. Require owner approval of the description and link. Keep an empty array when none are announced.
- Keep new links stable. If a chapter moves, add a permanent path redirect in `website/_redirects` and include the file in the build output. The version selector and search indexes use the CMake project version.
- The fonts are Source Serif 4 from the Fontsource variable package (5.3.2). The symbol sheet uses Lucide Static 0.468.0. Retain the license texts in `assets/`. The illustrated plates and hilltop image are project artwork. The demo frame shows that artwork loaded by `content/first-blit/main.bl`. Keep it separate from game captures.

## Preview the website on Cloudflare Pages

Use `main` as the production branch. Keep `website/initial` as a preview branch during review. Leave custom domains and production redirects unchanged. Deploy only the contents of `website/dist`.

### Existing Git-integrated Pages project

1. In **Workers & Pages**, open the project connected to the Blit repository. Under **Settings → Builds & deployments**, confirm that production tracks `main`. Keep automatic production deployments disabled during review. Under [branch controls](https://developers.cloudflare.com/pages/configuration/branch-build-controls/), allow preview builds for `website/initial`.
2. Set the repository root, build command and output directory described below. Set `PYTHON_VERSION` to a supported 3.12 release in the preview environment. Use the **Preview** environment for these checks.
3. Check **Deployments** for a preview of the website commit. If the branch was already pushed before configuration, use the manual preview procedure below. Check the commit SHA and open the unique deployment URL rather than the production alias.

### Manual preview from a clean checkout

A dedicated [Direct Upload project](https://developers.cloudflare.com/pages/get-started/direct-upload/) is useful when production is not yet configured. Direct Upload projects cannot later switch to Git integration. Choose a separate, available project name. With Node.js and Wrangler installed, sign in with `npx wrangler@4 login`. To create the preview project once, run `npx wrangler@4 pages project create YOUR_PROJECT --production-branch main`. For an existing project, verify that the production branch is `main` before uploading.

[Preview links](https://developers.cloudflare.com/pages/configuration/preview-deployments/) are public by default. For private review, enable the preview access policy under **Settings → General** before the first upload and allow the reviewers. Restrict review to the preview URL.

Run these commands from a new checkout of the repository. Replace `YOUR_PROJECT` with the chosen Pages project name. Compare the printed SHA to the intended review revision before deploying.

```sh
set -eu
git fetch origin website/initial
git switch --detach origin/website/initial
git rev-parse HEAD
python3.12 -m venv website/.venv
website/.venv/bin/python -m pip install -r website/requirements.txt
website/.venv/bin/python website/build.py --refresh
website/.venv/bin/python website/validate.py
```

The refresh reads public releases and can update the local metadata cache. To reproduce the committed metadata exactly, omit `--refresh`. Use an unmodified checkout and check the refresh diff before upload.

```sh
git diff --exit-code -- website/content/releases.json
npx wrangler@4 pages deploy website/dist --project-name YOUR_PROJECT --branch website/initial --commit-hash "$(git rev-parse HEAD)"
```

Verify the printed URL is a **Preview** for the expected commit. Confirm the preview response has `X-Robots-Tag: noindex`, and check that a nonexistent route returns 404. With Access enabled, inspect responses in an authenticated browser. Verify the canonical URLs still use the primary domain. Review Home, Why Blit, Docs, Stdlib, Examples and Downloads on desktop and mobile. Test artwork at rest, section jumps, search, copy, version switching and a source ZIP. Leave the preview unmerged until visual review is complete.

## Build for Cloudflare Pages

Use repository root as the build root and `website/dist` as the output directory. Configure a Python 3.12 environment. No API token, external search service or client-side SDK is required. Use the following build command.

```sh
python3 -m pip install -r website/requirements.txt && python3 website/build.py --refresh && python3 website/validate.py
```

Keep Python assertions enabled. Refreshes query public GitHub Releases at build time, check uploaded assets and store metadata only. API, rate limit or asset failures stop the production build. Preserve the previous deployment until a refresh succeeds. After a new release, trigger a rebuild, verify every direct SDK button, digest, platform assignment and tag on a preview deployment, then promote it. All uploaded files appear in the release list. Update the SDK filename matcher in `project.py` if packaging conventions change.

Build the production manual from the selected stable release revision once there is one. To retain an edition, use a clean checkout of its actual release tag with the matching generator, run the production build and validation and run `website/.venv/bin/python website/snapshot.py /path/to/editions`. Store immutable version directories in the deployment inputs. Restore them under `website/.snapshots/` before building newer editions. Each contains `docs/`, `stdlib/` and `search.json`. Keep prior asset names and links available. Archived pages use their own versioned search data and permanent canonical URLs, with noindex to prefer the current manual.

## Domains and verification

1. Add `blit-lang.com` to the Pages project, configure the requested DNS records and verify HTTPS. Use `blit-lang.com` as the canonical host.
2. Enable proxied DNS and active TLS for `blit-lang.org`. Import [cloudflare-redirects.csv](cloudflare-redirects.csv) into a [Cloudflare Bulk Redirect list](https://developers.cloudflare.com/rules/url-forwarding/bulk-redirects/reference/csv-file-format/), then enable a rule for that list. The 301 rule matches the alternate host over HTTP or HTTPS and preserves paths and query strings. It leaves subdomains alone. Enable HTTPS for the primary domain. [Pages redirects](https://developers.cloudflare.com/pages/configuration/redirects/) cannot configure a domain redirect. The CSV stays outside the public site.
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
