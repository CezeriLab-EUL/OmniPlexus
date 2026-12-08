# doxygen-awesome theme (vendored)

Stylesheets for the HTML API documentation, copied unchanged from
[jothepro/doxygen-awesome-css](https://github.com/jothepro/doxygen-awesome-css).

- **Release:** `v2.5.0`
- **Files copied:** `doxygen-awesome.css`, `doxygen-awesome-sidebar-only.css`, `LICENSE`
- **License:** MIT, see [LICENSE](LICENSE)

Only these three files are kept. The rest of the upstream repository (the
JavaScript extensions, header template and examples) is not used.
`docs/Doxyfile` loads both CSS files through `HTML_EXTRA_STYLESHEET`.

## Updating

1. Find the latest tagged release on the
   [releases page](https://github.com/jothepro/doxygen-awesome-css/releases).
2. Download that release's source archive and replace the three files above
   with the ones from its top-level folder. Don't edit them by hand.
3. Update the release tag in this README.
4. Read the "Installation" and "Sidebar-only theme" sections of that release's
   README. If they list new required Doxyfile settings, add them to
   `docs/Doxyfile`.
5. Build the docs target and look over a few pages, including a class page
   and the search box.
