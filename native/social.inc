// Transport for an action that the user requested in the native UI. Only
// BloodDrop's signed-in SoundCloud origin makes requests. Never pass a
// credential or an unfiltered response to the host. A playback request
// may hand a short-lived CDN URL directly to the native player.
// Writes return only status and an optional numeric receipt.
#define BD_JS(...) L"" #__VA_ARGS__
static const WCHAR account_call[] = BD_JS(
(async function(request, nonce) {
    if (self !== top || location.origin !== "https://soundcloud.com") return;
    const finish = (status, id = 0) => {
        window.chrome.webview.postMessage(nonce + ":" + status + ":" + id);
    };
    let submitted = false;
    try {
        const task = JSON.parse(decodeURIComponent(request));
        const digits = value => typeof value === "string" && /^[1-9][0-9]{0,18}$/.test(value);
        const {owner, id, op, body, time} = task;
        const importing = op === 0 && owner === undefined && id === undefined;
        const reading = Number.isInteger(op) && op >= 20 && op <= 44;
        if (!importing && (!digits(owner) || !digits(id))) return finish(400);
        const signal = AbortSignal.timeout(reading ? 26000 : op === 16 ? 1500000 : 18000);
        let client = task.client;
        if (!client) client = window.__sc_hydration?.find(x => x.hydratable === "apiClient")?.data?.id;
        if (!client) {
            const response = await fetch("/", {credentials:"omit", redirect:"error", signal});
            if (!response.ok) return finish(response.status);
            const html = await response.text();
            const mark = html.indexOf("window.__sc_hydration");
            const first = html.indexOf("[", mark);
            const end = html.indexOf("</script>", first);
            if (mark < 0 || first < 0 || end < 0) return finish(424);
            const data = JSON.parse(html.slice(first, end).trim().replace(/;$/, ""));
            client = data.find(x => x.hydratable === "apiClient")?.data?.id;
        }
        if (!client || !/^[a-zA-Z0-9_-]{1,128}$/.test(client)) return finish(424);
        const token = await window.cookieStore.get("oauth_token");
        if (!token?.value) return finish(401);
        const send = (path, method, data, query = "") => {
            const headers = {Accept:"application/json", Authorization:"OAuth " + token.value};
            if (data) headers["Content-Type"] = "application/json; charset=utf-8";
            return fetch("https://api-v2.soundcloud.com/" + path + "?client_id=" + client + query, {
                credentials:"include", redirect:"error", cache:"no-store", signal, method, headers,
                body:data && JSON.stringify(data)
            });
        };
        const me = await send("me", "GET");
        if (!me.ok) return finish(me.status);
        const who = await me.json();
        if (importing) {
            const key = String(who.id || who.urn?.split(":").pop() || "");
            if (!digits(key) || !Number.isSafeInteger(Number(key)) || !who.permalink ||
                (who.urn && who.urn !== "soundcloud:users:" + key)) return finish(409);
            const profile = {id:Number(key), username:who.username || "", permalink:who.permalink,
                avatar_url:(who.avatar_url || "").split(/[?#]/)[0]};
            window.chrome.webview.postMessage(nonce + ":D20:" + JSON.stringify(profile));
            return finish(200);
        }
        if ((!who.id && !who.urn) || (who.id && String(who.id) !== owner) ||
            (who.urn && who.urn !== "soundcloud:users:" + owner)) return finish(409);
        const isOwner = entry => String(entry.user_id || entry.user?.id || "") === owner &&
            (!entry.user?.id || String(entry.user.id) === owner) &&
            (!entry.user?.urn || entry.user.urn === "soundcloud:users:" + owner);
        const ownedTrack = async () => {
            const response = await send("tracks/" + id,"GET");
            if (!response.ok) return {status:response.status};
            const row = await response.json();
            if (!isOwner(row) || String(row.id) !== id || row.sharing !== "private" ||
                (row.urn && row.urn !== "soundcloud:tracks:" + id)) return {status:409};
            return {status:200,row};
        };
        const ownedHls = row => {
            if (!row.streamable || row.state !== "finished" || !["ALLOW","MONETIZE"].includes(row.policy) ||
                !row.track_authorization || !Array.isArray(row.media?.transcodings)) return "";
            const base = "https://api-v2.soundcloud.com/";
            const prefix = base + "media/soundcloud:tracks:" + row.id + "/";
            for (const preset of ["aac_160k","aac_96k","abr_sq"]) {
                for (const item of row.media.transcodings) {
                    if (item?.snipped || item?.preset !== preset || item.format?.protocol !== "hls") continue;
                    if (typeof item.url !== "string" || !item.url.startsWith(prefix)) continue;
                    const [path,query,...extra] = item.url.split("?");
                    if (extra.length || !path.endsWith("/stream/hls") ||
                        !/^[a-zA-Z0-9_:/.-]+$/.test(path) || path.includes("..")) continue;
                    // Private transcodings can carry their own share key. Keep
                    // it inside this controller and never forward arbitrary
                    // query parameters from a media URL.
                    if (query !== undefined && (!/^secret_token=s-[a-zA-Z0-9_-]{5,128}$/.test(query) ||
                        (row.secret_token && query !== "secret_token=" + row.secret_token))) continue;
                    return {path:path.slice(base.length),query:query ? "&" + query : ""};
                }
            }
            return "";
        };
        const graph = (operationName,query,variables) => fetch("https://graph.soundcloud.com/graphql?client_id=" + client, {
            method:"POST", credentials:"include", redirect:"error", cache:"no-store", signal,
            headers:{Accept:"application/json", "Content-Type":"application/json", Authorization:"OAuth " + token.value},
            body:JSON.stringify({operationName,query,variables})
        });
        const parentUrn = "soundcloud:tracks:" + id;
        const interactionTypeUrn = "sc:interactiontype:reaction";
        const interactionTypeValueUrn = "sc:interactiontypevalue:like";
        const commentUrn = key => "soundcloud:comments:" + key;
        if (reading) {
            const allowed = new Set(("collection kind type user track playlist tracks id urn username avatar_url " +
                "permalink_url permalink artwork_url calculated_artwork_url waveform_url title short_title short_description " +
                "created_at duration genre sharing public playback_count likes_count favoritings_count reposts_count " +
                "comment_count followers_count track_count playlist_count followings_count is_album commentable " +
                "items city country_code verified read has_read started_at last_message sender sent_at content users " +
                "comment body timestamp track_id user_id comment_id origin played_at liked creator_liked").split(" "));
            const clean = (key,value) => {
                if (op === 42 && key === "streamable") return value === true;
                if (op === 42 && key === "description") return typeof value === "string" ? value.slice(0,5000) : "";
                if (key && !allowed.has(key) && !/^[0-9]+$/.test(key)) return undefined;
                if (key.endsWith("_url") && typeof value === "string") return value.split(/[?#]/)[0];
                return value;
            };
            const nextCursor = page => {
                const link = typeof page.next_href === "string" && page.next_href.startsWith("https://api-v2.soundcloud.com/") ? page.next_href : "";
                const next = link.match(/[?&]((?:offset|cursor)=[a-zA-Z0-9%+._~:=-]{1,500})(?:&|$)/);
                return next ? next[1] : "";
            };
            const publish = (topic, data) => {
                // Dynamic mix artwork needs a single opaque renderer parameter.
                // Separate it from durable discovery data and drop every other query.
                const images = new Set();
                const display = (key,value) => {
                    if ((key === "artwork_url" || key === "calculated_artwork_url") &&
                        typeof value === "string" && images.size < 160 &&
                        /^https:[/][/]al[.]sndcdn[.]com[/]labs-[a-zA-Z0-9_-]{5,150}[.]jpg[?]q=[a-zA-Z0-9+_=/%.-]{1,2000}$/.test(value)) images.add(value);
                    return clean(key,value);
                };
                const rows = JSON.stringify(topic === 20 || Array.isArray(data) ? data : data.collection, topic === 36 ? display : clean);
                const next = nextCursor(data);
                const extra = images.size ? ',"jackets":' + JSON.stringify([...images]) : "";
                const payload = topic === 20 ? rows : '{"cursor":"' + next + '","collection":' + rows + extra + '}';
                if (payload.length > 3000000) return false;
                window.chrome.webview.postMessage(nonce + ":D" + topic + ":" + payload);
                return true;
            };
            const mine = "users/" + owner;
            const routes = {21:"stream",22:mine + "/track_likes",23:"me/play-history/tracks",
                24:mine + "/playlist_likes",25:mine + "/playlists",26:mine + "/followings",
                27:"activities",28:mine + "/conversations",29:mine + "/conversations/" + id + "/messages",
                30:mine + "/followings/ids",31:"me/track_likes/ids",32:"me/track_reposts/ids",
                33:"me/playlist_likes/ids",34:mine + "/albums",35:"me/suggested/users/who_to_follow",
                36:"mixed-selections",38:"me/artist-shortcuts",
                40:"me/system_playlist_likes/urns",41:"me/playlist_reposts/ids"};
            const more = task.cursor || "";
            if (more && (typeof more !== "string" || !/^&(offset|cursor)=[a-zA-Z0-9%+._~:=-]{1,500}$/.test(more))) return finish(400);
            if (!publish(20, who)) return finish(413);
            if (op === 42) {
                if (id !== owner) return finish(409);
                const response = await send(mine + "/tracks","GET",undefined,
                    "&limit=50&linked_partitioning=1&representation=owner" + more);
                if (!response.ok) return finish(response.status);
                const page = await response.json();
                if (!Array.isArray(page.collection)) return finish(502);
                const collection = [];
                for (const row of page.collection) {
                    if (!isOwner(row) || !["public","private"].includes(row.sharing)) continue;
                    if (row.sharing === "public") collection.push(row);
                    else {
                        const {id,urn,title,duration,description,genre,created_at,sharing,commentable,
                            playback_count,likes_count,comment_count,reposts_count,user_id,waveform_url} = row;
                        collection.push({id,urn,title,duration,description,genre,created_at,sharing,commentable,streamable:!!ownedHls(row),
                            playback_count,likes_count,comment_count,reposts_count,user_id,waveform_url,
                            user:{id:who.id,permalink:who.permalink,username:who.username}});
                    }
                }
                // Owner collections can include a speculative offset even
                // when there are no more uploads. Check a single row on a
                // short page so a service-side page cap cannot hide tracks.
                const cursor = nextCursor(page);
                let next = page.collection.length && cursor && "&" + cursor !== more ? page.next_href : "";
                if (next && page.collection.length < 50) {
                    try {
                        const probe = await send(mine + "/tracks","GET",undefined,
                            "&limit=1&linked_partitioning=1&representation=owner&" + cursor);
                        if (probe.ok) {
                            const following = await probe.json();
                            if (Array.isArray(following.collection) && !following.collection.length) next = "";
                        }
                    } catch {
                        // A failed look-ahead leaves the manual control available.
                    }
                }
                return finish(publish(42,{collection,next_href:next}) ? 200 : 413);
            }
            if (op === 44) {
                const check = await ownedTrack();
                if (check.status !== 200) return finish(check.status);
                const media = ownedHls(check.row);
                if (!media) return finish(403);
                const reply = await send(media.path,"GET",undefined,media.query + "&track_authorization=" +
                    encodeURIComponent(check.row.track_authorization));
                if (!reply.ok) return finish(reply.status);
                const {url} = await reply.json();
                if (typeof url !== "string" || url.length >= 12288 || !url.startsWith("https://")) return finish(424);
                const link = new URL(url);
                if (link.username || link.password || link.hash || link.port ||
                    (link.hostname !== "playback.media-streaming.soundcloud.cloud" && !link.hostname.endsWith(".sndcdn.com")) ||
                    ["access_token","oauth_token","secret_token","track_authorization"].some(k=>link.searchParams.has(k))) return finish(424);
                window.chrome.webview.postMessage(nonce + ":D44:" + JSON.stringify({id,owner,url}));
                return finish(200);
            }
            if (op === 43) {
                const check = await ownedTrack();
                if (check.status !== 200) return finish(check.status);
                const order = task.oldest === true ? "oldest" : "newest";
                const response = await send("tracks/" + id + "/comments","GET",undefined,
                    "&threaded=1&filter_replies=0&limit=50&sort=" + order + (more || "&offset=0"));
                if (!response.ok) return finish(response.status);
                const page = await response.json();
                if (!Array.isArray(page.collection)) return finish(502);
                const collection = page.collection.filter(c => String(c.track_id) === id)
                    .map(({id,urn,track_id,user_id,user,body,timestamp,created_at,likes_count}) =>
                        ({id,urn,track_id,user_id,user,body,timestamp,created_at,likes_count}));
                return finish(publish(43,{collection,next_href:page.next_href}) ? 200 : 413);
            }
            if (op === 39) {
                if (!digits(task.creator) || !Array.isArray(task.comments) || !task.comments.length ||
                    task.comments.length > 50 || !task.comments.every(digits)) return finish(400);
                const ids = new Map(task.comments.map(c => [commentUrn(c),c]));
                const fields = "parentUrn:$track,interactionTypeUrn:$type,targetUrns:$targets";
                const result = await graph("UserInteractions",
                    "query UserInteractions($track:String!,$type:String!,$targets:[String!]!,$artist:String){" +
                    "user:userInteractions(" + fields + "){targetUrn userInteraction interactionCounts{count interactionTypeValueUrn}}" +
                    "creator:userInteractions(" + fields + ",createdByProfileUrn:$artist){targetUrn userInteraction}}",
                    {track:parentUrn,type:interactionTypeUrn,targets:[...ids.keys()],artist:"soundcloud:users:" + task.creator});
                if (!result.ok) return finish(result.status);
                const res = await result.json();
                if (res.errors?.length || !Array.isArray(res.data?.user) || !Array.isArray(res.data?.creator)) return finish(424);
                const own = new Map(res.data.user.map(v => [v.targetUrn,v]));
                const artist = new Set(res.data.creator.filter(v => v.userInteraction === interactionTypeValueUrn).map(v => v.targetUrn));
                const collection = [];
                for (const [urn,key] of ids) {
                    const row = own.get(urn);
                    const count = row?.interactionCounts?.find(c => c.interactionTypeValueUrn === interactionTypeValueUrn)?.count || 0;
                    if (!Number.isSafeInteger(count) || count < 0) return finish(424);
                    collection.push({id:key,track_id:id,likes_count:count,liked:row?.userInteraction === interactionTypeValueUrn,creator_liked:artist.has(urn)});
                }
                return finish(publish(39,collection) ? 200 : 413);
            }
            if (op === 37) {
                if (more && !/^&offset=[0-9]{1,5}$/.test(more)) return finish(400);
                const page = await send("playlists/" + id,"GET",undefined,"&show_tracks=true");
                if (!page.ok) return finish(page.status);
                const item = await page.json();
                if (String(item.id) !== id || !isOwner(item) || !Array.isArray(item.tracks)) return finish(403);
                const start = more ? Number(more.slice(8)) : 0;
                const batch = item.tracks.slice(start,start + 40);
                const missing = batch.filter(t => Number.isSafeInteger(t?.id) && !t.title).map(t => t.id);
                const tracks = new Map();
                if (missing.length) {
                    const full = await send("tracks","GET",undefined,"&ids=" + missing.join(","));
                    if (!full.ok) return finish(full.status);
                    const songs = await full.json();
                    for (const t of Array.isArray(songs) ? songs : songs.collection) tracks.set(t.id,t);
                }
                const collection = batch.map(t => tracks.get(t?.id) || t).filter(t => t && t.sharing === "public" && t.title);
                const next = start + 40 < item.tracks.length ? "https://api-v2.soundcloud.com/playlists/" + id + "?offset=" + (start + 40) : "";
                return finish(publish(37,{collection,next_href:next}) ? 200 : 413);
            }
            const requestPage = async topic => {
                if (topic === 31 || topic === 32) {
                    const ids = new Set(), seen = new Set();
                    let cursor = op === topic ? more : "";
                    let page;
                    do {
                        if (seen.has(cursor)) return 502;
                        seen.add(cursor);
                        const result = await send(routes[topic],"GET",undefined,"&limit=200&linked_partitioning=1" + cursor);
                        if (!result.ok) return result.status;
                        page = await result.json();
                        const rows = Array.isArray(page) ? page : page?.collection;
                        if (!Array.isArray(rows) || rows.some(x => !Number.isSafeInteger(x) || x <= 0)) return 502;
                        for (const id of rows) ids.add(id);
                        const next = nextCursor(page);
                        cursor = next && rows.length ? "&" + next : "";
                    } while (cursor && seen.size < 25 && ids.size < 50000);
                    return publish(topic,{collection:[...ids],next_href:cursor && page.next_href}) ? 200 : 413;
                }
                const limit = topic === 38 ? 1000 : topic === 30 || topic === 33 || topic === 40 || topic === 41 ? 5000 : topic === 36 ? 12 : topic === 35 ? 20 : 50;
                const result = await send(routes[topic],"GET",undefined,"&limit=" + limit + "&linked_partitioning=1" + (op === topic ? more : ""));
                if (!result.ok) return result.status;
                const page = await result.json();
                if (!page || (!Array.isArray(page.collection) && !Array.isArray(page))) return 502;
                return publish(topic, page) ? 200 : 413;
            };
            // Refresh membership as well as the visible page. Older likes
            // may have been removed from another device.
            if (op === 22 && !more) {
                const status = await requestPage(22);
                if (status !== 200) return finish(status);
                const likes = await requestPage(31);
                return finish(likes);
            }
            if (op !== 20) return finish(await requestPage(op));
            const queue = [31,22,36,21,23,26,38,32,35,33,30,40,41];
            let ok = 0, failed = 0;
            const worker = async () => {
                while (queue.length && !signal.aborted && failed !== 429 && failed !== 401) {
                    const topic = queue.shift();
                    try {
                        const status = await requestPage(topic);
                        if (status === 200) ok++;
                        else if (failed !== 401 && failed !== 429) failed = status;
                    } catch { if (!failed) failed = 599; }
                }
            };
            await Promise.all([worker(),worker(),worker()]);
            return finish(failed === 429 || failed === 401 || !ok ? failed || 599 : 200);
        }
        const likes = "users/" + owner + "/track_likes/" + id;
        const following = "me/followings/" + id;
        const reposts = "me/track_reposts/" + id;
        let privateTrack;
        if (task.owned) {
            if (![3,17,18,19].includes(op)) return finish(400);
            const check = await ownedTrack();
            if (check.status !== 200) return finish(check.status);
            privateTrack = check.row;
        }
        if (op === 3) {
            if (typeof body !== "string" || !body.trim() || [...body].length > 500 ||
                !Number.isSafeInteger(time) || time < -1 ||
                (privateTrack && (!privateTrack.commentable || time > privateTrack.duration))) return finish(422);
            // Use the same mutation for public and private discussions.
            // The sharing token never enters native messages, links or caches.
            const input = {trackUrn:parentUrn, body, token:privateTrack?.secret_token || null};
            if (time >= 0) input.timestamp = time;
            submitted = true;
            const response = await graph("PostTrackComment",
                "mutation PostTrackComment($input:CreateTrackCommentInput!){" +
                "createTrackComment(input:$input){comment{urn body trackTime user{urn}}}}",{input});
            if (!response.ok) return finish(response.status);
            const result = await response.json();
            const row = result.data?.createTrackComment?.comment;
            const key = row?.urn?.split(":").pop();
            if (result.errors?.length || !digits(key) || row.urn !== commentUrn(key) ||
                row.user?.urn !== "soundcloud:users:" + owner || row.body !== body ||
                (time >= 0 && row.trackTime !== time)) return finish(598);
            return finish(201,key);
        }
        if (op === 16) {
            if (id !== owner || typeof body !== "string" || !body.trim() || [...body].length > 100 ||
                typeof task.description !== "string" || [...task.description].length > 500 ||
                typeof task.genre !== "string" || [...task.genre].length > 100 ||
                !["private","public"].includes(task.sharing)) return finish(422);
            // Web sessions use SoundCloud's own upload form. Developer tokens
            // have their own multipart worker in soundcloud.c.
            const stage = step => window.chrome.webview.postMessage(nonce + ":P:" + step);
            stage(1);
            const formUrl = "/n/upload?embedded=crossfade";
            const local = {credentials:"same-origin",redirect:"error",cache:"no-store",signal};
            const form = await fetch(formUrl, local);
            if (!form.ok) return finish(form.status);
            const html = await form.text();
            const chunks = text => [...new Set(text.split("static/chunks/").slice(1)
                .map(v => v.match(/^[a-zA-Z0-9_-]{1,70}[.]js/)?.[0]).filter(Boolean))];
            const files = chunks(html);
            const asset = async name => {
                if (!name || !/^[a-zA-Z0-9_-]{1,70}[.]js$/.test(name)) return "";
                const result = await fetch("https://assets.web.soundcloud.cloud/_next/static/chunks/" + name,
                    {credentials:"omit",redirect:"error",signal});
                return result.ok ? result.text() : "";
            };
            const reference = (text,name) => {
                const pattern = new RegExp('createServerReference[)][(]"([a-f0-9]{40,64})",[^;]{0,150}?"(createUploadPolicyAction|createTrackAction)"[)]','g');
                for (const match of text.matchAll(pattern)) if (match[2] === name) return match[1];
                return "";
            };
            // Only accept action references served by this deployment.
            // Chunk names are fast paths, never action IDs or session data.
            const pick = (hint,index) => files.includes(hint) ? hint : files.at(index);
            const [loader,editor] = await Promise.all([
                asset(pick("3v1mkg4a2j1pa.js",-42)),asset(pick("0lxj3mc9nsaz0.js",-13))
            ]);
            const makeTrack = reference(editor,"createTrackAction");
            const deps = chunks(loader);
            const candidates = deps.includes("2v1yfcr3sw1k4.js") ? ["2v1yfcr3sw1k4.js"] : deps.slice(0,8);
            let makePolicy = reference(editor,"createUploadPolicyAction");
            for (const name of candidates) {
                if (!makeTrack || makePolicy) break;
                makePolicy = reference(await asset(name),"createUploadPolicyAction");
            }
            if (!makeTrack || !makePolicy) return finish(406);
            const action = async (key,values) => {
                const response = await fetch(formUrl,{...local,method:"POST",
                    headers:{"Next-Action":key,"Content-Type":"text/plain;charset=UTF-8",Accept:"text/x-component"},
                    body:JSON.stringify(values)});
                if (!response.ok) return {status:response.status};
                if (!response.headers.get("content-type")?.includes("text/x-component")) return {status:424};
                const flight = await response.text();
                const line = flight.split(String.fromCharCode(10)).find(row=>row.startsWith("1:{"));
                return line ? {status:200,data:JSON.parse(line.slice(2))} : {status:424};
            };
            stage(2);
            const data = await fetch("https://soundcloud.com/__blooddrop_upload__/" + nonce.slice(1,-1),
                {credentials:"omit",redirect:"error",cache:"no-store",signal});
            const suffix = data.headers.get("X-BloodDrop-Audio")?.toLowerCase();
            if (!data.ok || !suffix || !/^[.](wav|mp3|flac|aif|aiff|ogg|m4a|aac|wma)$/.test(suffix)) return finish(415);
            const file = await data.blob();
            if (!file.size || String(file.size) !== task.bytes) return finish(415);
            const filename = "track" + suffix;
            const type = "audio/" + ({mp3:"mpeg",m4a:"mp4",aif:"aiff",wma:"x-ms-wma"}[suffix.slice(1)] || suffix.slice(1));
            const policy = await action(makePolicy,[filename,file.size,type]);
            if (policy.status !== 200) return finish(policy.status);
            const target = policy.data;
            if (target?.__typename !== "UploadPolicy" || target.method !== "PUT" ||
                !Array.isArray(target.headers) || !/^[a-zA-Z0-9_.-]{1,200}$/.test(target.uid)) return finish(424);
            const store = new URL(target.url);
            const host = "soundcloud-upload.s3.amazonaws.com";
            if (store.origin !== "https://" + host || store.username || store.password ||
                store.pathname !== "/" + target.uid || !store.search || store.hash) return finish(424);
            const permitted = new Set(["content-disposition","x-amz-server-side-encryption","x-amz-acl",
                "x-amz-storage-class","x-amz-meta-user-id","content-type"]);
            const headers = {"content-type":type};
            for (const header of target.headers) {
                const name = header.key.toLowerCase();
                if (name === "host" && header.value === host) continue;
                if (name === "content-length" && String(header.value) === task.bytes) continue;
                if (!permitted.has(name)) return finish(424);
                headers[name] = header.value;
            }
            if (headers["x-amz-meta-user-id"] !== owner || headers["x-amz-acl"] !== "private") return finish(409);
            stage(3);
            const transferred = await fetch(store.href,{credentials:"omit",redirect:"error",method:"PUT",
                headers,body:file,signal,referrerPolicy:"no-referrer"});
            if (!transferred.ok) return finish(transferred.status);
            stage(4);
            // A large file can outlive the original session. Verify again
            // before associating the asset with a SoundCloud account.
            const check = await send("me","GET");
            if (!check.ok) return finish(check.status);
            const account = await check.json();
            if (String(account.id) !== owner || (account.urn && account.urn !== "soundcloud:users:" + owner) ||
                (await window.cookieStore.get("oauth_token"))?.value !== token.value) return finish(409);
            const trackInput = {title:body,permalink:"",genre:task.genre,originalFilename:filename,tagList:[],
                description:task.description,shareAccess:task.sharing.toUpperCase(),labelName:"",
                purchaseUrl:null,purchaseTitle:null,releaseDate:null,
                publisherMetadata:{artist:account.username || account.permalink,explicit:false,publisher:null,
                    pLine:null,isrc:null,iswc:null,releaseTitle:null,writerComposer:null,containsMusic:null},
                snippetPresets:{startSeconds:0,endSeconds:20},firstFansPreEnrollment:"NOT_ENROLLED",
                downloadable:false,apiStreamable:true,feedable:true,embeddable:true,commentable:true,
                revealComments:true,revealStats:true,license:"all-rights-reserved"};
            submitted = true;
            const created = await action(makeTrack,[{uid:target.uid,trackInput}]);
            if (created.status !== 200) return finish(created.status === 424 ? 598 : created.status);
            const key = created.data?.urn?.split(":").pop();
            if (!digits(key) || created.data.__typename !== "Track" ||
                created.data.urn !== "soundcloud:tracks:" + key) return finish(598);
            stage(5);
            const confirmed = await send("tracks/" + key,"GET");
            if (!confirmed.ok) return finish(598);
            const track = await confirmed.json();
            if (!isOwner(track) || String(track.id) !== key || track.sharing !== task.sharing) return finish(598);
            return finish(201,key);
        }
        if (op === 17 || op === 18) {
            if (!digits(task.comment)) return finish(400);
            const targetUrn = commentUrn(task.comment);
            const add = op === 17;
            const operation = add ? "UpsertInteraction" : "RemoveInteraction";
            const field = add ? "upsertInteraction" : "removeInteraction";
            const selection = add ? "{parentUrn targetUrn interactionTypeUrn interactionTypeValueUrn}" : "";
            const input = {parentUrn,targetUrn,interactionTypeUrn,interactionTypeValueUrn};
            submitted = true;
            const result = await graph(operation,"mutation " + operation + "($input:InteractionInput!){" +
                field + "(input:$input)" + selection + "}", {input});
            if (!result.ok) return finish(result.status);
            const res = await result.json();
            const row = res.data?.[field];
            if (res.errors?.length || !row || (add && Object.keys(input).some(k => row[k] !== input[k]))) return finish(598);
            return finish(result.status,task.comment);
        }
        let command;
        switch (op) {
            case 1: command = [likes, "PUT"]; break;
            case 2: command = [likes, "DELETE"]; break;
            case 19: {
                if (!digits(task.comment)) return finish(400);
                const path = "comments/" + task.comment;
                const check = await send(path, "GET");
                if (!check.ok) return finish(check.status);
                const row = await check.json();
                if (!isOwner(row) || String(row.id) !== task.comment || String(row.track_id) !== id ||
                    (row.urn && row.urn !== commentUrn(task.comment)) || (row.user?.urn && row.user.urn !== "soundcloud:users:" + owner) ||
                    (row.track?.id && String(row.track.id) !== id)) return finish(403);
                command = [path, "DELETE"];
                break;
            }
            case 4: case 5:
                if (owner === id) return finish(422);
                command = [following, op === 4 ? "POST" : "DELETE"];
                break;
            case 6: case 7:
                command = [reposts, op === 6 ? "PUT" : "DELETE"];
                break;
            case 8:
                if (owner === id || typeof body !== "string" || !body.trim() || [...body].length > 500) return finish(422);
                command = ["users/" + owner + "/conversations/" + id, "POST", {contents:body}];
                break;
            case 13: {
                const playlistId = task.playlist;
                if (!digits(playlistId)) return finish(422);
                const path = "playlists/" + playlistId;
                const loaded = await send(path,"GET",undefined,"&show_tracks=true");
                if (!loaded.ok) return finish(loaded.status);
                const playlist = await loaded.json();
                if (String(playlist.id) !== playlistId || !isOwner(playlist) || playlist.is_album) return finish(403);
                const tracks = playlist.tracks;
                if (!Array.isArray(tracks) || tracks.length !== playlist.track_count ||
                    tracks.some(item => !Number.isSafeInteger(item?.id) || item.id <= 0)) return finish(412);
                if (tracks.some(item => String(item.id) === id)) return finish(208,playlistId);
                if (!Number.isSafeInteger(Number(id))) return finish(422);
                const items = tracks.map(item => ({id:item.id}));
                items.push({id:Number(id)});
                command = [path,"PUT",{playlist:{tracks:items}}];
                break;
            }
            case 14:
                if (typeof body !== "string" || !body.trim() || [...body].length > 100 ||
                    !["private","public"].includes(task.sharing) || !Number.isSafeInteger(Number(id))) return finish(422);
                command = ["playlists","POST",{playlist:{title:body,sharing:task.sharing,tracks:[{id:Number(id)}]}}];
                break;
            case 9: case 10:
                command = ["me/playlist_reposts/" + id, op === 9 ? "PUT" : "DELETE"];
                break;
            case 11: case 12:
                if (task.system) {
                    if (id !== owner || typeof task.system !== "string" || task.system.length > 180 ||
                        !/^soundcloud:system-playlists:[A-Za-z0-9_:-]+$/.test(task.system)) return finish(422);
                    command = ["users/" + owner + "/system_playlist_likes/" + task.system, op === 11 ? "PUT" : "DELETE"];
                } else command = ["users/" + owner + "/playlist_likes/" + id, op === 11 ? "PUT" : "DELETE"];
                break;
            default: return finish(400);
        }
        submitted = true;
        const result = await send(...command);
        if (!result.ok) return finish(result.status);
        if (op === 13 || op === 14) {
            const doc = await result.json();
            const row = doc.playlist || doc;
            const key = String(row.id || "");
            if (!digits(key) || !isOwner(row) || (op === 13 && key !== task.playlist) ||
                (op === 14 && row.sharing !== task.sharing)) return finish(598);
            if (Array.isArray(row.tracks) && row.tracks.length === row.track_count &&
                !row.tracks.some(t => String(t?.id) === id)) return finish(598);
            return finish(result.status,key);
        }
        if (op === 8) {
            const sent = (await result.json()).last_message;
            if (!sent || String(sent.sender?.id) !== owner || sent.content !== body) return finish(598);
        }
        if (result.headers.get("content-type")?.includes("text/html")) return finish(598);
        finish(result.status, op === 19 ? task.comment : 0);
    } catch {
        finish(submitted ? 598 : 599);
    }
})
);
#undef BD_JS

static struct {
    WCHAR *script;
    WCHAR correlation[40];
    BOOL loaded, sent, reading, upload;
    int status, progress;
    Key result;
} social;

static void script_free(void) {
    if(social.script) {
        SecureZeroMemory(social.script,wcslen(social.script)*sizeof(WCHAR));
        free(social.script);
        social.script=NULL;
    }
}
static void social_clear(void) {
    script_free();
    ZeroMemory(&social,sizeof(social));
}
static void social_complete(int code,Key result) {
    if(!social.correlation[0] || social.status)return;
    social.status=code;
    social.result=result;
    script_free();
    if(mode==-1 && code!=200) {
        deliver(-code,NULL,0);
        PostMessageW(window,WM_CLOSE,0,0);
    }
    bd_web_wake();
}
static void social_send(void) {
    if(!browser || (mode!=15 && mode!=-1) || !social.script || !social.loaded || social.sent || social.status)return;
    social.sent=TRUE;
    HRESULT hr=browser->lpVtbl->ExecuteScript(browser,social.script,NULL);
    script_free();
    if(FAILED(hr))social_complete(599,0);
}
static HRESULT STDMETHODCALLTYPE social_ready_invoke(ICoreWebView2NavigationCompletedEventHandler *self,
    ICoreWebView2 *sender,ICoreWebView2NavigationCompletedEventArgs *args) {
    (void)self;
    if(sender!=browser || (mode!=15 && mode!=-1) || !window)return S_OK;
    BOOL ok=FALSE;
    LPWSTR url=NULL;
    social.loaded=SUCCEEDED(args->lpVtbl->get_IsSuccess(args,&ok)) && ok &&
        SUCCEEDED(sender->lpVtbl->get_Source(sender,&url)) && url && !wcsncmp(url,L"https://soundcloud.com/",23);
    CoTaskMemFree(url);
    if(social.loaded)social_send();
    else social_complete(599,0);
    return S_OK;
}
HANDLER(ICoreWebView2NavigationCompletedEventHandler,social_ready,
    ID(0xd33a35bf,0x1c49,0x4f98,0x93,0xab,0x00,0x6e,0x05,0x33,0xfe,0x1c));

static HRESULT STDMETHODCALLTYPE receipt_invoke(ICoreWebView2WebMessageReceivedEventHandler *self,
    ICoreWebView2 *sender,ICoreWebView2WebMessageReceivedEventArgs *args) {
    (void)self;
    if(sender!=browser || !window || (mode!=15 && mode!=-1) || !social.sent || !social.correlation[0])return S_OK;
    LPWSTR source=NULL, msg=NULL;
    size_t len=wcslen(social.correlation);
    if(SUCCEEDED(args->lpVtbl->get_Source(args,&source)) && source && !wcsncmp(source,L"https://soundcloud.com/",23) &&
        SUCCEEDED(args->lpVtbl->TryGetWebMessageAsString(args,&msg)) && msg &&
        !wcsncmp(msg,social.correlation,len) && msg[len]==L':') {
        const WCHAR *p=msg+len+1;
        if(social.progress && !social.status && p[0]==L'P' && p[1]==L':' && p[2]>=L'1' && p[2]<=L'5' && !p[3]) {
            if(p[2]-L'0'>social.progress) {
                social.progress=p[2]-L'0';
                bd_web_wake();
            }
        } else if(social.reading && !social.status && *p==L'D' && wcsspn(p+1,L"0123456789")==2 && p[3]==L':' && p[4]==L'{' && wcslen(p+4)<=3000000) {
            int topic=(int)wcstoul(p+1,NULL,10);
            int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,p+4,-1,NULL,0,NULL,NULL);
            if(topic>=20 && topic<=44 && size>1 && size<=(int)MAX_BODY && (mode!=-1 || (topic==20 && size<=16384))) {
                BYTE *data=malloc((size_t)size);
                if(data && WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,p+4,-1,(char*)data,size,NULL,NULL)==size)
                    deliver(mode==-1 ? 5 : topic,data,(ULONG)size-1);
                else { free(data); social_complete(599,0); }
            } else social_complete(413,0);
        } else if(wcslen(p)<30 && wcsspn(p,L"0123456789")==3 && p[3]==L':' && p[4] &&
            wcsspn(p+4,L"0123456789")==wcslen(p+4) && wcslen(p+4)<=19) {
            int code=(int)wcstoul(p,NULL,10);
            Key result=_wcstoui64(p+4,NULL,10);
            if(code>=200 && code<=599)social_complete(code,result);
        }
    }
    CoTaskMemFree(msg);
    CoTaskMemFree(source);
    return S_OK;
}
HANDLER(ICoreWebView2WebMessageReceivedEventHandler,receipt,
    ID(0x57213f19,0x00e6,0x49fa,0x8e,0x07,0x89,0x8e,0xa0,0x1e,0xcb,0xd2));

static int queue_site_request(const WCHAR *payload,int reading) {
    if(social.correlation[0] || !payload || !*payload)return 0;
    size_t len=wcslen(payload);
    if(len>32768 || wcsspn(payload,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~%")!=len)return 0;
    GUID guid;
    if(FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(&guid,social.correlation,ARRAYSIZE(social.correlation)))return 0;
    size_t cap=ARRAYSIZE(account_call)+len+80;
    social.script=calloc(cap,sizeof(WCHAR));
    if(!social.script || swprintf_s(social.script,cap,L"%ls(\"%ls\",\"%ls\")",account_call,payload,social.correlation)<0) {
        social_clear();
        return 0;
    }
    social.reading=reading==1;
    social.upload=reading==2;
    social.progress=social.upload?-1:0;
    social_send();
    return 1;
}

int bd_site_send(Key key,Key account,const WCHAR *payload,int reading) {
    if(!window || mode!=15 || key!=profile || !key || key==GUEST || !account || account!=owner)return 0;
    return queue_site_request(payload,reading);
}

int bd_site_progress(Key key,Key account) {
    if(mode!=15 || !window || key!=profile || account!=owner || social.progress<1)return 0;
    return social.progress;
}

int bd_site_status(Key key,Key account,Key *result) {
    if(mode!=15 || !window || profile!=key || account!=owner || !social.correlation[0])return 598;
    if(!social.status)return 0;
    int code=social.status;
    *result=social.result;
    BOOL loaded=social.loaded;
    social_clear();
    social.loaded=loaded;
    return code;
}
