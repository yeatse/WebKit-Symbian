# Cached modules

Checks imports and exports of every form, with modules that are compiled and
with modules whose bytecode comes from the disk cache.

```sh
python3 Tools/Symbian/tests/module-cache/serve.py
```

Open `http://127.0.0.1:8783/`, wait ten seconds for the bytecode to be written,
restart the browser and open the page again. Both visits show `PASS 14/14`.
