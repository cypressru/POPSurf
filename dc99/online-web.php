<?php
/* POPSurf (DC99 edition) - https helper. Upload to dc99.net as  online/web.php  (plain http, never redirect it to https).
   The Dreamcast has no TLS, so POPSurf asks this file to fetch https:// pages for it:
       GET/POST /online/web.php?u=<the https address, url-encoded>
   It passes the browser's cookies and form data along, and hands back the page, its type, its cookies and any
   redirect - without following redirects itself, so the Dreamcast keeps track of where it really is.
   The leg between the Dreamcast and this server is plain HTTP, so POPSurf only uses this helper when the
   user has turned it on, and only for sites its own TLS cannot open.
   Safety: only public IPv4 http/https addresses (never this server's own network), 2 MB per answer, 20 s
   per fetch, and a per-address request budget so the helper is not a free open proxy. The User-Agent check
   only keeps casual visitors out; anyone can send that header, which is what the budget is for.
   Nothing is logged; the budget keeps one small counter file per client address in the temp directory. */

header('Cache-Control: no-store');
$fail = function ($code, $msg) {
    http_response_code($code); header('Content-Type: text/html; charset=utf-8');
    echo '<html><body bgcolor="#0c0e11" text="#ece8e1"><h3 style="color:#ff7b00">POPSurf</h3><p>', htmlspecialchars($msg), '</p></body></html>';
    exit;
};

$ua = $_SERVER['HTTP_USER_AGENT'] ?? '';
if (stripos($ua, 'POPSurf') === false && stripos($ua, 'DreamSurf') === false && stripos($ua, 'DC99Web') === false) $fail(403, 'This helper is only for the POPSurf browser on Dreamcast.');
if (!function_exists('curl_init')) $fail(500, 'cURL is not available on this server.');

/* request budget: DC99_WEB_RATE requests per minute per client address (a picture-heavy page is ~40) */
$rate = (int)(getenv('DC99_WEB_RATE') ?: 120);
$bucket = sys_get_temp_dir() . '/dc99web-' . hash('sha256', $_SERVER['REMOTE_ADDR'] ?? '') . '-' . intdiv(time(), 60);
$fh = @fopen($bucket, 'c+');
if ($fh && flock($fh, LOCK_EX)) {
    $n = (int)stream_get_contents($fh) + 1;
    ftruncate($fh, 0); rewind($fh); fwrite($fh, (string)$n); fflush($fh); flock($fh, LOCK_UN); fclose($fh);
    if ($n > $rate) { header('Retry-After: 60'); $fail(429, 'Too many pages at once. Wait a minute and try again.'); }
    if (mt_rand(0, 199) === 0)   /* now and then, sweep last minutes' counters */
        foreach (glob(sys_get_temp_dir() . '/dc99web-*') ?: [] as $old)
            if (filemtime($old) < time() - 180) @unlink($old);
}

$u = (string)($_GET['u'] ?? '');
$p = parse_url($u);
if (!$p || !in_array(strtolower($p['scheme'] ?? ''), ['https', 'http'], true) || empty($p['host']) || strlen($u) > 2000)
    $fail(400, 'That address could not be opened.');

/* never reach into dc99.net's own network: the host has to resolve to public addresses only */
$host = $p['host'];
$ips = filter_var($host, FILTER_VALIDATE_IP) ? [$host] : (@gethostbynamel($host) ?: []);
if (!$ips) $fail(502, 'Could not find ' . $host . '.');
foreach ($ips as $ip)
    if (!filter_var($ip, FILTER_VALIDATE_IP, FILTER_FLAG_NO_PRIV_RANGE | FILTER_FLAG_NO_RES_RANGE)) $fail(403, 'That address is not on the public internet.');
$port = (int)($p['port'] ?? (strtolower($p['scheme']) === 'https' ? 443 : 80));
if (!in_array($port, [80, 443, 8080, 8443], true)) $fail(403, 'That port is not allowed.');

$method = $_SERVER['REQUEST_METHOD'] === 'POST' ? 'POST' : 'GET';
$send = ['User-Agent: ' . $ua, 'Accept: ' . ($_SERVER['HTTP_ACCEPT'] ?? '*/*'), 'Accept-Language: en'];
if (!empty($_SERVER['HTTP_COOKIE'])) $send[] = 'Cookie: ' . $_SERVER['HTTP_COOKIE'];
if (!empty($_SERVER['HTTP_RANGE'])) $send[] = 'Range: ' . $_SERVER['HTTP_RANGE'];

$status = 0; $ctype = ''; $loc = ''; $cookies = [];
$ch = curl_init($u);
curl_setopt_array($ch, [
    CURLOPT_RETURNTRANSFER => true, CURLOPT_FOLLOWLOCATION => false, CURLOPT_ENCODING => '',
    CURLOPT_CONNECTTIMEOUT => 8, CURLOPT_TIMEOUT => 20, CURLOPT_HTTPHEADER => $send,
    CURLOPT_PROTOCOLS => CURLPROTO_HTTP | CURLPROTO_HTTPS,
    CURLOPT_IPRESOLVE => CURL_IPRESOLVE_V4,   /* only the IPv4 addresses checked above */
    CURLOPT_RESOLVE => [$host . ':' . $port . ':' . $ips[0]],   /* connect to the address that was checked above */
    CURLOPT_HEADERFUNCTION => function ($ch, $line) use (&$status, &$ctype, &$loc, &$cookies) {
        if (preg_match('#^HTTP/\S+\s+(\d{3})#', $line, $m)) { $status = (int)$m[1]; $cookies = []; $loc = ''; $ctype = ''; }
        elseif (stripos($line, 'Content-Type:') === 0) $ctype = trim(substr($line, 13));
        elseif (stripos($line, 'Location:') === 0) $loc = trim(substr($line, 9));
        elseif (stripos($line, 'Set-Cookie:') === 0) $cookies[] = trim(substr($line, 11));
        return strlen($line);
    },
    CURLOPT_NOPROGRESS => false,
    CURLOPT_PROGRESSFUNCTION => function ($ch, $dlt, $dl) { return $dl > 2 * 1024 * 1024 ? 1 : 0; },   /* stop past 2 MB */
]);
if ($method === 'POST') {
    curl_setopt($ch, CURLOPT_POST, true);
    if (stripos($_SERVER['CONTENT_TYPE'] ?? '', 'multipart/form-data') !== false) {
        /* a file upload (e.g. a VMU save): PHP has already unpacked it, so send the same fields and files on */
        /* cURL takes a flat list: name="a[]" / name="a[b]" fields come back from PHP as arrays, so flatten them again */
        $fields = [];
        $flat = function ($v, $k) use (&$flat, &$fields) {
            if (is_array($v)) foreach ($v as $kk => $vv) $flat($vv, $k . '[' . $kk . ']');
            else $fields[$k] = (string)$v;
        };
        foreach ($_POST as $k => $v) $flat($v, $k);
        foreach ($_FILES as $k => $f)
            if (is_array($f) && is_string($f['tmp_name'] ?? null) && $f['tmp_name'] !== '' && ($f['error'] ?? 1) === UPLOAD_ERR_OK)
                $fields[$k] = new CURLFile($f['tmp_name'], $f['type'] ?: 'application/octet-stream', $f['name']);
        curl_setopt($ch, CURLOPT_POSTFIELDS, $fields);   /* (cURL writes its own multipart Content-Type) */
    } else {
        curl_setopt($ch, CURLOPT_POSTFIELDS, file_get_contents('php://input'));
        if (!empty($_SERVER['CONTENT_TYPE'])) curl_setopt($ch, CURLOPT_HTTPHEADER, array_merge($send, ['Content-Type: ' . $_SERVER['CONTENT_TYPE']]));
    }
}
$body = curl_exec($ch);
$err = curl_error($ch);
curl_close($ch);
if ($body === false || !$status) $fail(502, 'The site did not answer' . ($err ? ' (' . $err . ')' : '') . '.');

http_response_code($status);
header('Content-Type: ' . ($ctype ?: 'text/html'));
foreach ($cookies as $c) header('Set-Cookie: ' . $c, false);
if ($loc !== '') header('Location: ' . $loc);
header('X-DC99-Web: ' . $u);
echo $body;
