from pathlib import Path

dir_a = Path("dir_a")
dir_b = Path("dir_b")

# Create destination directory if it doesn't exist
dir_b.mkdir(parents=True, exist_ok=True)

for file in dir_a.glob("*.txt"):
    new_file = dir_b / file.name
    new_file.touch()

print("Done!")
