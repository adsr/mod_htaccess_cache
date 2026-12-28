APXS ?= apxs

mod_name := mod_htaccess_cache

all: $(mod_name).la

$(mod_name).la: $(mod_name).c
	$(APXS) -c -Wc,-Wall $<

install: all
	$(APXS) -i $(mod_name).la

bench: 
	docker run --rm $$(docker build --no-cache -f Dockerfile.bench -q .)

clean:
	rm -rf .libs $(mod_name).la $(mod_name).lo $(mod_name).o $(mod_name).slo

.PHONY: all install bench clean
