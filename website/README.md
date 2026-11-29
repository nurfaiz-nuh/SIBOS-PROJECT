# website

Project-level web frontend, intentionally outside `components/`.

- `index.html`: frontend entry point
- `css/`: stylesheets
- `js/`: browser-side behavior

This is separate from the ESP-IDF firmware components. A future web server can
serve these static assets from the device filesystem or another hosting target.
