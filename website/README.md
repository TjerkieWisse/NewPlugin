# fortyvolts.com

The website: plain HTML and CSS, no build step. `index.html` is the KITNAP page, `thanks.html` is
the "getting started" page for buyers (linked from emails, support and the FAQ). The checkout links
have no Success URL: Polar's own confirmation page shows the key and the installers straight away. Fonts (Geist, Geist Mono, Michroma; SIL Open Font License, texts in
`fonts/`), the FortyVolts logo and the screenshot are the plugin's own.

**Hosting:** a Cloudflare Worker that only serves these files (`wrangler.jsonc` in the repository
root), connected to this repository with Workers Builds: Worker name `fortyvolts`, build command
empty, deploy command `npx wrangler deploy`, custom domain fortyvolts.com. Every push to the branch
updates the site.

`try.html` is the free trial page (3 kits with a trial key from Polar; see the main README). The
"Hear it" section plays demos from `demos/demos.json`: make one from a song you may publish with
`tools/make_web_demo.sh <song> <id> "<title>" ["<credit>"] [start] [seconds]` (it runs the plugin's
pipeline and writes `demos/<id>/`). The test beat in there is a placeholder.

**Test links (Polar sandbox, for trying the flow; never on the public pages):**
- KITNAP: https://sandbox-api.polar.sh/v1/checkout-links/polar_cl_XLB7dCxip7oOCtrvBeixUavSc4UmI2pWgbo0R00mvXg/redirect
- KITNAP Trial: https://sandbox-api.polar.sh/v1/checkout-links/polar_cl_Lv8bXWgSaEEIJtPrF6lhvmsOh5GdjsoB4GpTt40xtFc/redirect

**Before launch:**
- Each `href="#buy"` with class `buy-link` gets the live Polar checkout link, and the price card's
  "launching soon" line and "Tell me when it launches" button become a Buy button (€49 / $49).
- `try.html`: the "Get your free trial" button becomes a link to the live KITNAP Trial checkout link
  (`disabled` until then), and the launch note goes.
- `thanks.html`: check the live customer portal's address (`https://polar.sh/fortyvolts/portal`).
- Replace the test-beat demo with real tracks.
- The Mac installer on Polar is the signed and notarized one from the build (every build makes one). The Windows one is unsigned for now: the FAQ and the install steps say what to click.
- Have a lawyer read `terms.html`, `privacy.html` and `refunds.html` (drafts) and the FAQ answer about
  using the sounds in releases, and add the business's KvK number and address under "Who we are".

To preview: `python3 -m http.server --directory website`, then open http://localhost:8000.
