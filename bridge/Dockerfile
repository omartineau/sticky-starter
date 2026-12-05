FROM python:3.13-slim AS build
COPY --from=ghcr.io/astral-sh/uv:0.11.26 /uv /usr/local/bin/uv
WORKDIR /app
COPY pyproject.toml uv.lock ./
RUN uv sync --frozen --no-dev
FROM python:3.13-slim
WORKDIR /app
COPY --from=build /app/.venv ./.venv
COPY . .
RUN useradd --uid 10001 --create-home sticky && mkdir /data && chown sticky:sticky /data
USER sticky
ENV STICKY_DATA_DIR=/data
EXPOSE 8090
CMD ["/app/.venv/bin/uvicorn", "service:create_app", "--factory", "--host", "0.0.0.0", "--port", "8090"]
