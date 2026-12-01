# fortyvolts.com

The website: plain HTML and CSS, no build step. `index.html` is the KITNAP page, `thanks.html` is
where Polar sends buyers after paying (set the checkout link's Success URL to
`https://fortyvolts.com/thanks`). Fonts (Geist, Geist Mono, Michroma; SIL Open Font License, texts in
`fonts/`), the FortyVolts logo and the screenshot are the plugin's own.

**Hosting:** a Cloudflare Worker that only serves these files (`wrangler.jsonc` in the repository
root), connected to this repository with Workers Builds: Worker name `fortyvolts`, build command
empty, deploy command `npx wrangler deploy`, custom domain fortyvolts.com. Every push to the branch
updates the site.

**Before launch:**
- Each `href="#buy"` with class `buy-link` gets the live Polar checkout link, and the price card's
  "launching soon" line and "Tell me when it launches" button become a Buy button (€49 / $49).
- `thanks.html`: the installers' download links (`#download-mac`, `#download-windows`) and the live customer portal (`#account`).
- Have a lawyer read the FAQ answer about using the sounds in releases.

To preview: `python3 -m http.server --directory website`, then open http://localhost:8000.
