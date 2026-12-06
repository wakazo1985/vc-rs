"""Probe current storage behavior, without exposing the signed location or token."""
import urllib.request,urllib.error,os
class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,*args,**kw):return None
url="https://api.github.com/repos/wakazo1985/vc-rs/actions/artifacts/16004073742/zip"
try:
    opener=urllib.request.build_opener(NoRedirect)
    req=urllib.request.Request(url,headers={"Authorization":"Bearer "+os.environ["GH_TOKEN"],"Accept":"application/vnd.github+json","User-Agent":"artifact-range-probe"})
    try:
        response=opener.open(req,timeout=30)
    except urllib.error.HTTPError as e:
        response=e
    print("API_STATUS",response.code,flush=True)
    location=response.headers.get("Location")
    if location and location.startswith("https://"):
        # Do not send GitHub credentials to the storage endpoint.
        for first,last in [(0,1048575),(268435456,269484031)]:
            req=urllib.request.Request(location,headers={"Range":f"bytes={first}-{last}","Accept-Encoding":"identity"})
            with urllib.request.urlopen(req,timeout=30) as r:
                data=r.read(1048577)
                print("RANGE_STATUS",r.status,"CONTENT_RANGE",r.headers.get("Content-Range"),"ACCEPT_RANGES",r.headers.get("Accept-Ranges"),"BYTES",len(data),flush=True)
except Exception as e:
    print("RANGE_PROBE_UNAVAILABLE",type(e).__name__,flush=True)
