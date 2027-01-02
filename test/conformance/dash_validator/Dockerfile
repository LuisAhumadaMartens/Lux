FROM ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd

COPY --from=eclipse-temurin:8-jre@sha256:cba57bb506447fab0e462a01b9ef71b511a0c5cd182c5b05834702daa23cebff \
    /opt/java/openjdk /opt/java

ENV PATH=/opt/java/bin:$PATH

RUN apt-get update \
    && apt-get install -y --no-install-recommends ca-certificates ffmpeg g++ git make \
    php-cli php-curl php-xml python3 \
    && rm -rf /var/lib/apt/lists/*

RUN git init -q /opt/validator \
    && git -C /opt/validator fetch -q --depth 1 https://github.com/Dash-Industry-Forum/DASH-IF-Conformance.git 4f818a06ea10861e33e2f42ec24ce4026e4d938f \
    && git -C /opt/validator checkout -q FETCH_HEAD \
    && make -C /opt/validator/ISOSegmentValidator/public/linux -j"$(nproc)"
