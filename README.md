## Grup üyeleri

| Ad Soyad | Öğrenci No |
|---|---|
| Ebubekir Doğan (grup temsilcisi) | G231210082 |
| Şahin Bağcı | G231210066 |
| Yusuf Tecik | G231210013 |

# Üretici–Tüketici ve Kilitlenme Tespiti (Grup 12)

İşletim Sistemleri dönem projesi. C ve POSIX thread'leri ile yazılmış çok thread'li bir
üretici–tüketici sistemi. Thread'ler sınırlı tamponlar üzerinden veri alışverişi yapar.
Tamponlar iki sayma semaforu ve bir mutex ile korunur. Bir izleme thread'i kilitlenmeleri
bekleme grafı üzerinden tespit eder ve bir kurban seçerek çözer.

## Gereksinimler

Linux ya da WSL (Ubuntu), `gcc` ve `make`.

## Derleme

```
make            # uretici_tuketici programını derler
make tsan       # ThreadSanitizer ile uretici_tuketici_tsan programını derler
make clean      # derleme çıktılarını siler
```

## Çalıştırma

```
./uretici_tuketici <config_dosyasi> [-q] [--sirali]
```

- `-q`: Olaylar ekrana basılmaz, sadece log dosyasına yazılır. Program sonundaki özet yine
  ekrana basılır.
- `--sirali`: Ara tüketiciler kilitleri hep aynı sırayla alır (config'te önce tanımlanan tamponun
  kilidi önce). Böylece çevrimsel bekleme oluşmaz.

Örnekler:

```
make run                                          # configs/ornek.conf ile çalıştırır
./uretici_tuketici configs/deney3.conf            # kilitlenme oluşur, tespit edilip çözülür
./uretici_tuketici configs/deney3.conf --sirali   # kilitlenme oluşmaz
make deneyler                                     # deneyleri -q ile sırayla çalıştırır (~6 dk)
```

Program config dosyasındaki süre (`t`) dolunca thread'leri durdurur, hepsini bekler ve bir özet
basar. Özette her tampon için doğruluk kontrolü (`uretilen = tuketilen + kalan`), verim, bekleme
ve bloke süreleri, kilit çekişmesi, kilitlenme ve geri alma sayıları bulunur.

## Çıktı dosyaları

Dosya adları config dosyasının adından üretilir, `outputs/` klasörü yoksa oluşturulur.

| Dosya | İçerik |
|---|---|
| `outputs/deney3.log` | Tüm olaylar: üretim, tüketim, kilit alma ve bırakma, kilitlenme, kurtarma |
| `outputs/deney3_ozet.txt` | Program sonundaki özet |
| `outputs/deney3_sirali.log`, `outputs/deney3_sirali_ozet.txt` | `--sirali` ile yapılan koşu |

## Config dosyası formatı

Her satırda bir tanım bulunur. `//` işaretinden sonrası yorumdur, boş satırlar atlanır.
Satırların sırası serbesttir.

| Satır | Anlamı |
|---|---|
| `A[22]` | A tamponu 22 gözlü |
| `t:20` | Program 20 saniye çalışır |
| `P1>A` | Üretici P1, A tamponuna üretir |
| `A>C1` | Tüketici C1, A tamponundan tüketir |
| `B>C3>A` | Ara tüketici C3, B'den alır, değeri 2 ile çarpıp A'ya koyar |
| `P1:2` | P1'in periyodu 2 ms |

Kurallar:

- Tampon adları tek büyük harftir. Thread kimlikleri harfle başlar ve en az 2 karakterdir (P1, C12).
- `t` ve her thread'in periyodu verilmelidir. Değerler 1 ile 1.000.000 arasında tamsayıdır.
- En az 3 thread gerekir. En fazla 8 tampon ve 64 thread tanımlanabilir.
- Hatalı bir dosyada program hataları satır numarasıyla yazar ve çalışmaz.

Örnek (`configs/ornek.conf`'tan kısaltılmış):

```
A[22]
B[12]
t:20
P1>A
P3>B
A>C1
B>C3>A
P1:2
P3:2
C1:2
C3:2
```

## Deneyler

| Config | Deney |
|---|---|
| `configs/deney1.conf` | Düşük yük |
| `configs/deney2.conf` | Yüksek yük |
| `configs/deney3.conf` | Kilitlenme: C1 ve C2 kilitleri zıt sırada alır |
| `configs/deney4.conf` | Darboğaz: yavaş üreticiler, hızlı tüketiciler |
| `configs/deney5.conf` | Döngüsel bağımlılık: öğeler A ile B arasında döner |

Her deney 60 saniye sürer. `scripts/deneyleri_calistir.sh` (ya da `make deneyler`) hepsini sırayla
çalıştırır, Deney 3'ü bir de `--sirali` ile koşar. Sonuçlar `outputs/` klasöründedir.

ThreadSanitizer bazı WSL çekirdeklerinde açılışta hata verirse:

```
setarch $(uname -m) -R ./uretici_tuketici_tsan configs/ornek.conf
```
