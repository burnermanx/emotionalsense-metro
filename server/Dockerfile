FROM golang:1.27.5-bookworm@sha256:d545147393d9f53226bb60624f0f53a6173493c9d3eb456ec800e15b9152036e AS build
# empty without BuildKit: Go then builds for this machine
ARG TARGETOS
ARG TARGETARCH
ARG VERSION=dev
WORKDIR /src
COPY . .
RUN CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH GOPROXY=off GOTOOLCHAIN=local \
    go build -buildvcs=false -trimpath -ldflags "-s -w -X main.version=$VERSION" -o /out/metro-server . \
 && mkdir -m 1777 /out/tmp && mkdir /state && mkdir -p /out/etc/ssl/certs /out/licenses \
 && cp /etc/ssl/certs/ca-certificates.crt /out/etc/ssl/certs/ && cp /usr/local/go/LICENSE /out/licenses/go
FROM scratch
COPY --from=build /out/ /
# the server's key: a volume made from this folder belongs to the user that runs
COPY --from=build --chown=65532:65532 /state /state
USER 65532:65532
ENV METRO_LISTEN=:47310
ENV XDG_CONFIG_HOME=/state
EXPOSE 47310/udp
HEALTHCHECK --interval=30s --timeout=3s --start-period=5s CMD ["/metro-server", "status"]
ENTRYPOINT ["/metro-server"]
