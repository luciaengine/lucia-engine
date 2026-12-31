# Film Stocks package

Optional pack of 49 display-referred sRGB `.cube` LUTs (7 film stocks × 7 scan/print processes) for the **Film Simulation** post-processing effect.

- **Opt-in (`enabledByDefault: false`):** Enable **Film Stocks** in the Package Manager (which also requires **Film Simulation**).
- **Stocks:** Vision3 50D, Vision3 250D, Vision3 500T, Portra 400, Tri-X 400 B&W, Eterna 250D, Eterna 500T.
- **Processes:** Lab Scan, Print 2383, Print 3513, RA-4 Endura, Push +2, Bleach Bypass, Silver B&W.
- The 49 combinations produce 46 distinct grades (on Tri-X 400 B&W, Lab Scan, Print 2383, and Print 3513 match; Silver B&W matches across Vision3 250D and Tri-X 400 B&W).
- Any custom `Stock + Process.cube` file placed in your project's `Assets/Film Stocks/` folder overrides a same-named LUT from this package.

## License

These LUTs are **not** MIT-licensed. They derive from [spektrafilm](https://github.com/andreavolpato/spektrafilm) by Andrea Volpato (`3bb2c2d`) and are distributed separately under **CC BY-SA 4.0**. Finished games, renders, and photographs graded with these LUTs carry no copyleft.

Keep `Licenses/SPEKTRAFILM_LICENSE.txt` and `Licenses/CHANGELOG.txt` with the LUT files whenever redistributing or modifying them. See the preamble inside `Licenses/SPEKTRAFILM_LICENSE.txt` for attribution details and author requests.
