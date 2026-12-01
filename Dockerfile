FROM alpine:3.20 AS build
RUN apk add --no-cache build-base
WORKDIR /src
COPY Makefile ./
COPY src ./src
RUN make

FROM alpine:3.20
RUN adduser -D -u 10001 app
WORKDIR /app
COPY --from=build /src/server ./server
COPY public ./public
USER app
EXPOSE 8080
CMD ["./server", "8080"]
