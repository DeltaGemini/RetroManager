# Compile the pages' JSX and bundle React, so the app needs no CDN and no
# in-browser compiler (see tools/build_frontend.js)
# (the packages it needs, with their versions: tools/frontend-build-packages.txt, which the tests use too)
FROM node:24-slim AS frontend
WORKDIR /build
COPY tools/frontend-build-packages.txt .
RUN npm install --no-save --no-audit --no-fund $(cat frontend-build-packages.txt)
COPY tools/build_frontend.js .
COPY frontend/ ./frontend/
RUN node build_frontend.js frontend

FROM python:3.11-slim

WORKDIR /app

# (xdelta3 applies xdelta patches: backend/rom_patch.py)
RUN apt-get update && apt-get install -y --no-install-recommends xdelta3 \
    && rm -rf /var/lib/apt/lists/*

COPY backend/requirements.txt .
# Nothing needs setuptools or wheel at run time (lxml and Pillow ship wheels with
# their own libraries), so the final image drops them.
RUN pip install --no-cache-dir -r requirements.txt \
    && pip uninstall -y setuptools wheel

COPY backend/ ./backend/
COPY --from=frontend /build/frontend/ ./frontend/

RUN mkdir -p /roms /media

ENV PYTHONUNBUFFERED=1
ENV ROMS_PATH=/roms
ENV MEDIA_PATH=/media

EXPOSE 5000

ENV PYTHONPATH=/app
# One worker: the background scrape, upload staging and caches live in its memory.
# Threads serve requests side by side; the long timeout covers big uploads and
# slow scraping sources.
CMD ["gunicorn", "--workers", "1", "--threads", "16", "--timeout", "600", "--bind", "0.0.0.0:5000", "--access-logfile", "-", "backend.app:app"]
