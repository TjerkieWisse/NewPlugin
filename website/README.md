# fortyvolts.com

The website: plain HTML and CSS, no build step. `index.html` is the KITNAP page, `thanks.html` is
where Polar sends buyers after paying (set the checkout link's Success URL to
`https://fortyvolts.com/thanks`). Fonts (Geist, Geist Mono, Michroma; SIL Open Font License, texts in
`fonts/`), the FortyVolts logo and the screenshot are the plugin's own.

**Hosting:** Cloudflare Pages, from this repository: build command empty, output directory
`website`, custom domain fortyvolts.com. Every push to the branch updates the site.

**Before launch:**
- Each `href="#buy"` with class `buy-link` gets the live Polar checkout link, and the price card's
  "Coming soon" and "Tell me when it launches" become the price and a Buy button.
- `thanks.html`: the installer's download link (`#download`) and the live customer portal (`#account`).
- Have a lawyer read the FAQ answer about using the sounds in releases.

To preview: `python3 -m http.server --directory website`, then open http://localhost:8000.
