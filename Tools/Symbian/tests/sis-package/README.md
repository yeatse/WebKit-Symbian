# Installation packages

Runs `package-sis.sh` with miniature build outputs. Requires Python 3 and Bash.

```sh
python3 Tools/Symbian/tests/sis-package/run.py
```

The test checks the name, UID, vendor, installation paths and payload bytes of both
SIS packages, and the contents of `BrowserEngine.zip`. The programs have
to expand to the built ones. Use `--icu-data file` to check a build with ICU data in a
file of its own.
